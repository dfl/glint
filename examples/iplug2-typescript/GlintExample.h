#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "IPlugQueue.h"

#include <array>

// In the order of `Param` in ui/src/host.ts
enum EParams
{
  kDrive = 0,
  kCutoff,
  kResonance,
  kMix,
  kLevel,
  kMode,
  kTone,
  kNumParams
};

// In the order of `Msg` in ui/src/host.ts
enum EMsgTags
{
  kMsgScope = 0
};

/** A distortion with a low-pass filter. Its UI is the page in ui/. */
class GlintExample final : public iplug::Plugin
{
public:
  explicit GlintExample(const iplug::InstanceInfo& info);

  void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
  void OnReset() override;
  void OnIdle() override;

private:
  static constexpr int kScopePoints = 128;
  struct ScopeFrame { std::array<float, kScopePoints> in, out; };

  void scope(float in, float out);

  // Audio thread
  struct Filter { double low = 0., band = 0.; };
  std::array<Filter, 2> mFilters;
  double mTonePhase = 0.;
  ScopeFrame mFrame{};
  int mPoint = -1, mSkip = 0;   // -1: waiting for the input to rise through 0
  float mLastIn = 0.f;

  iplug::IPlugQueue<ScopeFrame> mFrames{ 8 };   // audio to UI
};
