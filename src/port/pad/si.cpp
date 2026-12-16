// Serial-interface queries the game makes: controller type per port and the steering-wheel library.
// No serial bus natively: connected ports report a standard controller, no wheel is ever attached.
#include "dolphin/si.h"

#include "pad_internal.h"
#include "port.h"

using namespace fzgx::port;

namespace {

struct SteeringChan {
  bool reset_pending = false;
};

SteeringChan g_steering[SI_MAX_CHAN];
SISteeringPollCallback g_poll_callback = nullptr;

}  // namespace

extern "C" {

u32 SIProbe(s32 chan) {
  if (chan < 0 || chan >= SI_MAX_CHAN) return SI_ERROR_NO_RESPONSE;
  return pad::port_connected(chan) ? SI_GC_CONTROLLER : SI_ERROR_NO_RESPONSE;
}

s32 SIResetSteeringAsync(s32 chan, SISteeringCallback callback) {
  if (chan < 0 || chan >= SI_MAX_CHAN) return SI_STEERING_ERR_NO_CONTROLLER;
  if (g_steering[chan].reset_pending) return SI_STEERING_ERR_BUSY;
  g_steering[chan].reset_pending = true;
  post_event([chan, callback] {
    g_steering[chan].reset_pending = false;
    if (callback) callback(chan, SI_STEERING_ERR_NO_CONTROLLER);
  });
  return SI_STEERING_ERR_NONE;
}

s32 SIReadSteering(s32, SISteeringStatus* status) {
  if (status) status->err = SI_STEERING_ERR_NO_CONTROLLER;
  return SI_STEERING_ERR_NO_CONTROLLER;
}

SISteeringPollCallback SISetSteeringCallback(SISteeringPollCallback callback) {
  SISteeringPollCallback old = g_poll_callback;
  g_poll_callback = callback;
  return old;
}

void SIControlSteering(s32, u32, s32) {}

}  // extern "C"
