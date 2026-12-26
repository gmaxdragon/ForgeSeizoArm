#pragma once
#include <stdint.h>

// Rev D.1 only. U5 SN74LV123ADR, 220 kOhm and 100 nF per channel.
// Nominal 22 ms pulse and 6.6 ms minimum retrigger time. Verify on a scope.
namespace Timing {
constexpr uint32_t TICK_US = 10000;
constexpr uint32_t MAX_TICK_GAP_US = 12500;
constexpr uint32_t TICK_HIGH_US = 8;
constexpr uint32_t PWM_US = 20000;
constexpr uint32_t MAX_PWM_GAP_US = 25000;
constexpr uint32_t MUTE_US = 40000;
constexpr uint32_t BURST_US = 340000;

constexpr bool tooLate(uint32_t tickAge, bool firstPwm, uint32_t pwmAge) {
  return tickAge > MAX_TICK_GAP_US || (!firstPwm && pwmAge > MAX_PWM_GAP_US);
}
constexpr bool tickDue(uint32_t age) {
  return age >= TICK_US && age <= MAX_TICK_GAP_US;
}
constexpr bool pwmDue(uint32_t elapsed, bool first, uint32_t age) {
  return elapsed >= MUTE_US && elapsed < BURST_US &&
         (first || (age >= PWM_US && age <= MAX_PWM_GAP_US));
}

// These exercise the same arithmetic as the device during an offline build.
static_assert(!tickDue(9999) && tickDue(10000) && tickDue(12500));
static_assert(!tickDue(12501) && tooLate(12501, true, 0));
static_assert(!tooLate(12500, false, 25000) && tooLate(0, false, 25001));
static_assert(!pwmDue(39999, true, 0) && pwmDue(40000, true, 0));
static_assert(!pwmDue(60000, false, 19999) && pwmDue(60000, false, 20000));
static_assert(!pwmDue(60000, false, 25001) && !pwmDue(340000, true, 0));
static_assert(tickDue(uint32_t(4999u - 0xffffec77u))); // Wrap after 5001 us.
}
