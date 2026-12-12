#include "Osc2Analog.h"

constexpr float Osc2Analog::kAnchorHz[Osc2Analog::kShapeAnchors];
constexpr float Osc2Analog::kSawTable[Osc2Analog::kShapeAnchors][5];
constexpr float Osc2Analog::kTriTable[Osc2Analog::kShapeAnchors][11];
constexpr float Osc2Analog::kSharkTable[Osc2Analog::kShapeAnchors][11];
constexpr float Osc2Analog::kPulseGainDb[Osc2Analog::kShapeAnchors];
constexpr double Osc2Analog::kPulseEq[2][3];
