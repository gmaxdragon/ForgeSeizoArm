#pragma once
#include <stdint.h>
enum State : uint8_t { ST_OFF, ST_WAIT_LOCK, ST_WAIT_TOOL, ST_RUN_LOCK, ST_RUN_TOOL, ST_FAULT };
enum Command : uint8_t { CMD_STOP, CMD_CLEAR, CMD_ARM_LOCK, CMD_ARM_TOOL, CMD_ALIVE };
enum Reason : uint8_t { WHY_OK, WHY_SWITCH_FAULT, WHY_CONTACT_LOST, WHY_LINK_LOST, WHY_TIMING, WHY_DRIVER, WHY_AUTH, WHY_ARM_EXPIRED, WHY_BUTTON_RELEASED, WHY_DISABLED };
struct Frame {
  uint8_t challenge[20], payload[20];
  uint32_t issuedAt, epoch;
};
