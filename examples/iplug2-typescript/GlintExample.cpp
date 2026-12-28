#include "GlintExample.h"
#include "IPlug_include_in_plug_src.h"

#include <algorithm>
#include <cmath>

using namespace iplug;

namespace {

double shape(int mode, double x)
{
  switch (mode)
  {
    case 1:  return std::clamp(x, -1., 1.);              // clip
    case 2:  return std::sin(x);                         // fold
    default: return std::tanh(x);                        // soft
  }
}

}  // namespace

GlintExample::GlintExample(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, 1))
{
  GetParam(kDrive)->InitDouble("Drive", 12., 0., 36., 0.1, "dB");
  GetParam(kCutoff)->InitFrequency("Cutoff", 8000., 40., 18000., 1.);
  GetParam(kResonance)->InitDouble("Resonance", 20., 0., 100., 0.1, "%");
  GetParam(kMix)->InitDouble("Mix", 100., 0., 100., 0.1, "%");
  GetParam(kLevel)->InitDouble("Output", -6., -36., 6., 0.1, "dB");
  GetParam(kMode)->InitEnum("Mode", 0, { "Soft", "Clip", "Fold" });
  GetParam(kTone)->InitBool("Test tone", false);

  // The page: index.html, index.css and index.js, built from ui/
  mEditorInitFunc = [this] {
    LoadFile("index.html", GetBundleID());
    EnableScroll(false);
  };
}

void GlintExample::OnReset()
{
  mFilters = {};
  mPoint = -1;
}

void GlintExample::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  const int nChans = std::min(NOutChansConnected(), 2);
  const double rate   = GetSampleRate();
  const double drive  = DBToAmp(GetParam(kDrive)->Value());
  const double output = DBToAmp(GetParam(kLevel)->Value());
  const double mix    = GetParam(kMix)->Value() / 100.;
  const int    mode   = GetParam(kMode)->Int();
  const bool   tone   = GetParam(kTone)->Bool();
  // Trapezoidal state variable filter
  const double g  = std::tan(PI * std::min(GetParam(kCutoff)->Value(), rate * 0.45) / rate);
  const double k  = 2. - 1.9 * GetParam(kResonance)->Value() / 100.;
  const double a1 = 1. / (1. + g * (g + k)), a2 = g * a1, a3 = g * a2;

  for (int s = 0; s < nFrames; ++s)
  {
    double toneSample = 0.;
    if (tone)
    {
      toneSample = 0.5 * std::sin(2. * PI * mTonePhase);
      mTonePhase += 110. / rate;
      mTonePhase -= std::floor(mTonePhase);
    }
    for (int c = 0; c < nChans; ++c)
    {
      const double in = tone ? toneSample : inputs[c][s];
      auto& f = mFilters[c];
      const double v3 = shape(mode, in * drive) - f.low;
      const double v1 = a1 * f.band + a2 * v3;
      const double v2 = f.low + a2 * f.band + a3 * v3;
      f.band = 2. * v1 - f.band;
      f.low  = 2. * v2 - f.low;
      const double out = (in + mix * (v2 - in)) * output;
      outputs[c][s] = out;
      if (c == 0) scope(static_cast<float>(in), static_cast<float>(out));
    }
  }
}

// About 20 ms of the left channel, from where the input rises through 0.
void GlintExample::scope(float in, float out)
{
  if (mPoint < 0 && mLastIn <= 0.f && in > 0.f) mPoint = mSkip = 0;
  mLastIn = in;
  if (mPoint < 0 || mSkip-- > 0) return;
  mSkip = static_cast<int>(GetSampleRate() * 0.02 / kScopePoints);
  mFrame.in[mPoint]  = in;
  mFrame.out[mPoint] = out;
  if (++mPoint < kScopePoints) return;
  mFrames.Push(mFrame);   // dropped when the UI is behind
  mPoint = -1;
}

// UI thread
void GlintExample::OnIdle()
{
  ScopeFrame frame;
  bool any = false;
  while (mFrames.Pop(frame)) any = true;
  if (any) SendArbitraryMsgFromDelegate(kMsgScope, sizeof frame, &frame);
}
