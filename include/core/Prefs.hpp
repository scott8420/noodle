#pragma once
// core/Prefs.hpp -- the user's look preferences (s010). GTK-free, selftested.
//
// One small JSON file in the user's config dir (the UI resolves the XDG path
// and hands it in, as with Recents): { "glow": 1.0 }. load is first-run and
// garbage tolerant (defaults), values are clamped on the way in and out.
//
// glow -- how strongly ideas, threads and dots glow in Space: 0 = off,
// 1 = the s008 look, 2 = as spacy as it goes. Scott, s010: "a variant value
// of glowing on the items ... to adjust the spacy look to their preference".

#include <string>

namespace noodle::core {

struct Prefs {
    static constexpr double kGlowMin = 0.0, kGlowMax = 2.0, kGlowDefault = 1.0;
    double glow = kGlowDefault;
};

double clamp_glow(double g);                       // NaN -> default; else into [min, max]
Prefs  load_prefs(const std::string& file);
bool   save_prefs(const std::string& file, const Prefs& p);

}  // namespace noodle::core
