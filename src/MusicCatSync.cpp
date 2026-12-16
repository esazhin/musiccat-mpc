// SPDX-License-Identifier: MIT
// MusicCat Catalog Sync -- an MPC insert effect that passes audio through untouched and, off the audio thread, syncs the
// MPC's projects and mixdowns to MusicCat (see DESIGN.md and app.h).
//
// Audio-thread rules kept here: parameterChanged() and process() only touch atomics and a few counters. Screen
// taps arrive on the audio thread, so a button only ORs a request bit into App; the worker does the work.

#include "mpc_plugin.h"

#include "app.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

namespace {

enum ParamIndex {
  kStatus = 0,   // read-only line; parameter 0 also takes the host's prepare nudge, so it must do nothing
  kSignIn,
  kSync,
  kSignOut,
  kMode,         // read-only, set by the plugin: which buttons the screen shows (Plugin Skins/TUI.json)
  kNumParams
};

constexpr int kModeOtherTrack = 3;           // a second copy: the first one does the syncing
constexpr int kTapMs = 300;                  // MPC can deliver one tap twice ~130 ms apart: same tap
constexpr int kDisplayGapFrames = 4410;      // at most one screen redraw per 100 ms (44.1 kHz)

// One App per process: two instances would race on the same refresh token (rotation) and upload twice.
std::atomic<bool> g_app_taken{false};

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

class MusicCatSync : public mpc::Plugin {
 public:
  MusicCatSync() : mpc::Plugin(makeInfo()) {
    addParam(mpc::floatParam("status", "Status", 0.0f, 1.0f, 0.0f));
    addParam(mpc::boolParam("signin", "Sign in", false));
    addParam(mpc::boolParam("sync", "Sync now", false));
    addParam(mpc::boolParam("signout", "Sign out", false));
    addParam(readOnly(mpc::choiceParam("mode", "Mode",
                                       {"Not signed in", "Waiting for sign-in", "Signed in", "On another track"})));
    bool expected = false;
    if (g_app_taken.compare_exchange_strong(expected, true)) app_ = std::make_unique<mcs::App>();
  }

  ~MusicCatSync() override {
    if (app_) {
      app_.reset();                // joins the threads
      g_app_taken = false;
    }
  }

  void process(mpc::ProcessContext& ctx) override {
    // audio: through, untouched (in place unless the host gave separate buffers)
    const int ch = ctx.numOutputs < ctx.numInputs ? ctx.numOutputs : ctx.numInputs;
    for (int c = 0; c < ch; ++c)
      if (ctx.inputs && ctx.inputs[c] && ctx.outputs[c] != ctx.inputs[c])
        std::memcpy(ctx.outputs[c], ctx.inputs[c], sizeof(float) * (size_t)ctx.numFrames);

    // a tapped button goes back to Off, so the next tap is a new one
    for (int i = kSignIn; i <= kSignOut; ++i) {
      if (!resetPending_[i].exchange(false)) continue;
      setNormalised(i, 0.0f);
      notifyHostParameterChanged(i);
    }

    // the screen's mode follows the app; a host write (project load, a knob) is put back on the next block
    const int mode = app_ ? app_->mode() : kModeOtherTrack;
    if (mode != pushedMode_ || modeRepush_.exchange(false)) {
      pushedMode_ = mode;
      setNormalised(kMode, (float)mode / (float)kModeOtherTrack);
      notifyHostParameterChanged(kMode);
      displayDue_ = true;
    }

    // redraw when the status line changed, paced
    framesSinceDisplay_ += ctx.numFrames;
    if (app_ && app_->changed.exchange(false)) displayDue_ = true;
    if (displayDue_ && framesSinceDisplay_ >= kDisplayGapFrames) {
      displayDue_ = false;
      framesSinceDisplay_ = 0;
      requestDisplayUpdate();
    }
  }

  void parameterChanged(int index, float plainValue) override {
    if (index == kMode) {          // only the plugin sets the mode
      if ((int)std::lround(plainValue) != pushedMode_) modeRepush_ = true;
      return;
    }
    if (index < kSignIn || index > kSignOut || plainValue < 0.5f) return;
    resetPending_[index] = true;
    const int64_t t = now_ms();
    if (t - lastTapMs_[index] < kTapMs) return;
    lastTapMs_[index] = t;
    if (!app_) return;
    if (index == kSignIn) app_->request_sign_in();
    else if (index == kSync) app_->request_sync();
    else app_->request_sign_out();
  }

  bool formatValue(int index, float plainValue, std::string& out) override {
    (void)plainValue;
    if (index == kStatus) {
      out = app_ ? app_->status() : "Running on another track";
      return true;
    }
    return false;   // the buttons keep On / Off (the skin generator reads that as a switch)
  }

 private:
  static mpc::PluginInfo makeInfo() {
    mpc::PluginInfo info;
    info.name = "Catalog Sync";                                         // = plugin.json "name"; the MPC shows the vendor above it
    info.vendor = "MusicCat";                                              // = plugin.json "manufacturer": the brand on the tile; author (plugin.json) is esazhin
    info.uniqueId = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);        // = plugin.json "uid"
    info.version = 110;                                                    // 0.1.1.0
    info.isInstrument = false;
    info.numInputs = 2;
    info.numOutputs = 2;
    info.tailSamples = 1;
    return info;
  }

  static constexpr char kUid[5] = "MCSy";

  // Not offered to automation: the plugin sets it, it is no sound setting.
  static mpc::Param readOnly(mpc::Param p) {
    p.automatable = false;
    return p;
  }

  std::unique_ptr<mcs::App> app_;
  std::atomic<bool> resetPending_[kNumParams] = {};
  int64_t lastTapMs_[kNumParams] = {};
  std::atomic<bool> modeRepush_{false};
  std::atomic<int> pushedMode_{-1};  // written by process(); parameterChanged may read it from the host's thread
  int framesSinceDisplay_ = 0;
  bool displayDue_ = false;
};

MPC_PLUGIN_ENTRY(MusicCatSync)
