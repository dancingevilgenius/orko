#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef ORKO_VOICE_SAMPLE_RATE
#define ORKO_VOICE_SAMPLE_RATE 8000
#endif

#ifndef ORKO_VOICE_BUFFER_SIZE
#define ORKO_VOICE_BUFFER_SIZE 512
#endif

static constexpr float kSampleRateHz = static_cast<float>(ORKO_VOICE_SAMPLE_RATE);
static constexpr size_t kRingBufferSize = ORKO_VOICE_BUFFER_SIZE;

// Orko is a high, squeaky wizard — start noticeably above normal speech.
static constexpr float kDefaultPitchRatio = 1.65f;
static constexpr float kMinPitchRatio = 1.0f;
static constexpr float kMaxPitchRatio = 2.2f;

static constexpr float kDefaultInputGain = 2.5f;
static constexpr float kDefaultVibratoDepth = 0.025f;  // fraction of pitch
static constexpr float kDefaultVibratoRateHz = 6.0f;

// Keep the read pointer this many samples behind the writer to avoid underruns.
static constexpr float kBufferLagSamples = 96.0f;
