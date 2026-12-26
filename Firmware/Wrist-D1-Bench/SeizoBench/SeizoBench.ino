// Rev D.1 fixture check only. Leave all real actuators disconnected.
// Espressif Arduino ESP32 core 3.3.12, ESP32C3 Dev Module.
// Both bundled BLE transports dispatch to the common one-argument callbacks.
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <esp_random.h>
#include <esp32-hal-rmt.h>
#include <mbedtls/md.h>
#include "Protocol.h"
#include "Timing.h"
#if __has_include("bench_key.h")
#include "bench_key.h"
static constexpr bool KEY_PRESENT = true;
#else
static const uint8_t BENCH_KEY[32] = {};
static constexpr bool KEY_PRESENT = false;
#endif
static_assert(sizeof BENCH_KEY == 32, "Use a 32-byte random control key");
static constexpr bool ALLOW_FIXTURE_OUTPUTS = false;
static constexpr uint8_t LOCK_TICK=4, TOOL_TICK=5, LOCK_PWM=6, TOOL_PWM=7;
static constexpr uint8_t FAULT_N=10, SEATED=0, LOCKED=1, BUTTON_N=3;
static constexpr uint32_t QUIET_MS=750, LINK_MS=220, ARM_MS=6000;
static const char *SERVICE="e203df50-fd8c-4312-92f5-eecb31b4d3d9";
static const char *READ_ID="e203df51-fd8c-4312-92f5-eecb31b4d3d9";
static const char *WRITE_ID="e203df52-fd8c-4312-92f5-eecb31b4d3d9";

static portMUX_TYPE guard=portMUX_INITIALIZER_UNLOCKED;
static volatile bool faultEdge=false, contactEdge=false;
static void ARDUINO_ISR_ATTR faultISR() {
  portENTER_CRITICAL_ISR(&guard);
  faultEdge=true;
  portEXIT_CRITICAL_ISR(&guard);
}
static void ARDUINO_ISR_ATTR contactISR() {
  portENTER_CRITICAL_ISR(&guard);
  contactEdge=true;
  portEXIT_CRITICAL_ISR(&guard);
}
static bool connected=false, haveChallenge=false, pending=false, overflowed=false;
static uint32_t epoch=0;
static Frame box={}, challenge={};
static uint8_t published[4]={ST_OFF,0,WHY_DISABLED,1};
static State mode=ST_OFF;
static Reason reason=WHY_OK;
static uint32_t offAt=0, armedAt=0, startedUs=0, lastAlive=0, lastTick=0, lastPwm=0;
static uint32_t seatBad=0, lockBad=0, btnChange=0, healthyFrom=0;
static uint16_t widthUs=1500;
static bool btnDown=false, released=false, firstPwm=true, ready=false, driverOK=true;
static rmt_data_t pulse[1]={};

static void linkChanged(bool up) {
  portENTER_CRITICAL(&guard);
  connected=up;
  ++epoch;
  haveChallenge=pending=overflowed=false;
  portEXIT_CRITICAL(&guard);
}

class Links final : public BLEServerCallbacks {
  void onConnect(BLEServer *) override { linkChanged(true); }
  void onDisconnect(BLEServer *) override { linkChanged(false); }
};
class Transport final : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *c) override {
    Frame f={};
    esp_fill_random(f.challenge,16);
    f.issuedAt=millis();
    portENTER_CRITICAL(&guard);
    memcpy(f.challenge+16,published,4);
    f.epoch=epoch;
    challenge=f;
    haveChallenge=connected;
    portEXIT_CRITICAL(&guard);
    c->setValue(f.challenge,20);
  }
  void onWrite(BLECharacteristic *c) override {
    if (c->getLength()!=20) return;
    uint8_t payload[20];
    memcpy(payload,c->getData(),20);
    portENTER_CRITICAL(&guard);
    if (connected && haveChallenge) {
      haveChallenge=false;
      if (pending) overflowed=true;
      else { box=challenge; memcpy(box.payload,payload,20); pending=true; }
    }
    portEXIT_CRITICAL(&guard);
  }
};
static bool authorized(const Frame &f) {
  if (!KEY_PRESENT || millis()-f.issuedAt>LINK_MS) return false;
  uint8_t input[24], mac[32];
  memcpy(input,f.challenge,20); memcpy(input+20,f.payload,4);
  const mbedtls_md_info_t *md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!md || mbedtls_md_hmac(md,BENCH_KEY,32,input,sizeof input,mac)!=0) return false;
  uint8_t diff=0;
  for (int i=0;i<16;i++) diff|=mac[i]^f.payload[4+i];
  return diff==0 && f.payload[1]==1;
}
static bool running() { return mode==ST_RUN_LOCK || mode==ST_RUN_TOOL; }
static bool waiting() { return mode==ST_WAIT_LOCK || mode==ST_WAIT_TOOL; }
static void stopNow(Reason why) {
  // The single in-flight RMT pulse may finish. No autonomous repeat.
  digitalWrite(LOCK_TICK,LOW); digitalWrite(TOOL_TICK,LOW);
  offAt=millis(); released=false;
  if (mode==ST_FAULT) return;
  mode=why==WHY_OK ? ST_OFF : ST_FAULT;
  reason=why;
}
static bool configurePulse(uint8_t p) {
  return rmtInit(p,RMT_TX_MODE,RMT_MEM_NUM_BLOCKS_1,1000000) && rmtSetEOT(p,0);
}
// Recheck after any wait and immediately before each new output. Never emit
// extra watchdog edges or PWM commands to catch up with a delayed loop.
static bool permitOutput(bool tool, uint32_t session, uint32_t &t) {
  portENTER_CRITICAL(&guard);
  const bool lost = !connected || epoch!=session;
  const bool tripped = faultEdge, opened = contactEdge, over = overflowed;
  portEXIT_CRITICAL(&guard);
  if (!ready || !running()) return false;
  if (tripped || !digitalRead(FAULT_N)) stopNow(WHY_SWITCH_FAULT);
  else if (digitalRead(BUTTON_N)) stopNow(WHY_BUTTON_RELEASED);
  else if (tool && (opened || !digitalRead(SEATED) || !digitalRead(LOCKED))) stopNow(WHY_CONTACT_LOST);
  else if (lost || millis()-lastAlive>LINK_MS) stopNow(WHY_LINK_LOST);
  else if (over) stopNow(WHY_AUTH);
  else {
    t=micros();
    if (Timing::tooLate(t-lastTick,firstPwm,t-lastPwm)) stopNow(WHY_TIMING);
    else if (t-startedUs>=Timing::BURST_US) stopNow(WHY_OK);
    else return true;
  }
  return false;
}
static void serviceOutputs(uint32_t session) {
  const bool tool=mode==ST_RUN_TOOL;
  const uint8_t tick=tool ? TOOL_TICK : LOCK_TICK;
  const uint8_t pwm=tool ? TOOL_PWM : LOCK_PWM;
  uint32_t t;
  if (!permitOutput(tool,session,t)) return;
  if (Timing::tickDue(t-lastTick)) {
    digitalWrite(tick,HIGH);
    delayMicroseconds(Timing::TICK_HIGH_US);
    digitalWrite(tick,LOW);
    lastTick=t;
    if (!permitOutput(tool,session,t)) return;
  }
  if (!Timing::pwmDue(t-startedUs,firstPwm,t-lastPwm)) return;
  if (!firstPwm && !rmtTransmitCompleted(pwm)) {
    ready=false; stopNow(WHY_DRIVER); return;
  }
  pulse[0].level0=1; pulse[0].duration0=widthUs;
  pulse[0].level1=0; pulse[0].duration1=20;
  if (!permitOutput(tool,session,t)) return;
  if (!rmtWriteAsync(pwm,pulse,1)) {
    ready=false; stopNow(WHY_DRIVER); return;
  }
  lastPwm=t;
  firstPwm=false;
}
void setup() {
  for (uint8_t p : {LOCK_TICK, TOOL_TICK, LOCK_PWM, TOOL_PWM}) {
    pinMode(p,OUTPUT); digitalWrite(p,LOW);
  }
  for (uint8_t p : {FAULT_N, SEATED, LOCKED, BUTTON_N}) pinMode(p,INPUT);
  attachInterrupt(FAULT_N,faultISR,FALLING);
  attachInterrupt(SEATED,contactISR,FALLING);
  attachInterrupt(LOCKED,contactISR,FALLING);
  uint8_t keyBits=0; for (auto k : BENCH_KEY) keyBits|=k;
  ready=ALLOW_FIXTURE_OUTPUTS && KEY_PRESENT && keyBits!=0;
  if (ready) {
    driverOK=configurePulse(LOCK_PWM) && configurePulse(TOOL_PWM);
    if (!driverOK) { ready=false; stopNow(WHY_DRIVER); }
  }
  if (!ready && driverOK) reason=WHY_DISABLED;
  BLEDevice::init("Seizo-D-Bench");
  BLEServer *server=BLEDevice::createServer();
  server->setCallbacks(new Links());
  BLEService *svc=server->createService(SERVICE);
  auto *status=svc->createCharacteristic(READ_ID,BLECharacteristic::PROPERTY_READ);
  auto *rx=svc->createCharacteristic(WRITE_ID,BLECharacteristic::PROPERTY_WRITE);
  status->setCallbacks(new Transport()); rx->setCallbacks(new Transport());
  svc->start(); BLEDevice::getAdvertising()->addServiceUUID(SERVICE);
  offAt=seatBad=lockBad=btnChange=healthyFrom=millis();
  BLEDevice::startAdvertising();
}
void loop() {
  static uint32_t previousEpoch=0;
  static bool restart=false;
  static uint32_t disconnectedAt=0;
  Frame f={};
  bool online, got, over, faultSeen, openSeen;
  uint32_t session;
  portENTER_CRITICAL(&guard);
  faultSeen=faultEdge; faultEdge=false;
  openSeen=contactEdge; contactEdge=false;
  online=connected; session=epoch; over=overflowed; overflowed=false;
  got=pending; if (got) f=box; pending=false;
  portEXIT_CRITICAL(&guard);
  if (session!=previousEpoch) {
    if (running() || waiting()) stopNow(WHY_LINK_LOST);
    previousEpoch=session; restart=!online; disconnectedAt=millis();
  }
  if (restart && !online && millis()-disconnectedAt>=500) {
    restart=false; BLEDevice::startAdvertising();
  }
  bool verified=got && online && f.epoch==session && authorized(f);
  const uint32_t now=millis();
  const bool seated=digitalRead(SEATED), locked=digitalRead(LOCKED);
  const bool fault=faultSeen || !digitalRead(FAULT_N), pressed=!digitalRead(BUTTON_N);
  if (!seated || openSeen) seatBad=now;
  if (!locked || openSeen) lockBad=now;
  if (pressed!=btnDown) { btnDown=pressed; btnChange=now; }
  if (fault) { healthyFrom=now; stopNow(WHY_SWITCH_FAULT); }
  if (running() || waiting()) {
    if (over || (got && !verified)) stopNow(WHY_AUTH);
    else if (!online || now-lastAlive>LINK_MS) stopNow(WHY_LINK_LOST);
    else if (mode!=ST_RUN_LOCK && (openSeen || !seated || ((mode==ST_WAIT_TOOL || mode==ST_RUN_TOOL) && !locked))) stopNow(WHY_CONTACT_LOST);
    else if (running() && !pressed) stopNow(WHY_BUTTON_RELEASED);
    else if (running() && micros()-startedUs>=Timing::BURST_US) stopNow(WHY_OK);
    else if (waiting() && now-armedAt>=ARM_MS) stopNow(WHY_ARM_EXPIRED);
  }
  if (verified && !over && !fault && (f.payload[0]==CMD_STOP || f.payload[0]==CMD_ALIVE || f.challenge[16]==uint8_t(mode))) {
    const uint8_t op=f.payload[0];
    const uint16_t us=uint16_t(f.payload[2])|(uint16_t(f.payload[3])<<8);
    if (op==CMD_STOP) stopNow(WHY_OK);
    else if (op==CMD_CLEAR && mode==ST_FAULT && ready && !pressed && now-btnChange>=80 &&
             now-offAt>=QUIET_MS && now-healthyFrom>=QUIET_MS) {
      mode=ST_OFF; reason=WHY_OK; offAt=now;
    } else if ((op==CMD_ARM_LOCK || op==CMD_ARM_TOOL) && ready && mode==ST_OFF && !pressed &&
               now-btnChange>=80 && now-offAt>=QUIET_MS && now-seatBad>=100 &&
               (op==CMD_ARM_LOCK || now-lockBad>=100) && us>=1470 && us<=1530) {
      mode=op==CMD_ARM_LOCK ? ST_WAIT_LOCK : ST_WAIT_TOOL;
      widthUs=us; armedAt=now; lastAlive=f.issuedAt; released=false;
    } else if (op==CMD_ALIVE && (waiting() || running())) lastAlive=f.issuedAt;
    else if (running() || waiting()) stopNow(WHY_AUTH);
  }
  if (waiting()) {
    if (!pressed && now-armedAt>=80) released=true;
    if (released && pressed && now-btnChange>=30) {
      mode=mode==ST_WAIT_LOCK ? ST_RUN_LOCK : ST_RUN_TOOL;
      startedUs=micros(); lastTick=startedUs-Timing::TICK_US; firstPwm=true;
    }
  }
  if (running()) serviceOutputs(session);
  portENTER_CRITICAL(&guard);
  published[0]=uint8_t(mode);
  published[1]=uint8_t(seated)|(locked<<1)|(pressed<<2)|(fault<<3)|(ready<<4);
  published[2]=uint8_t(reason); published[3]=1;
  portEXIT_CRITICAL(&guard);
  delay(1);
}


