#include "core/Prefs.hpp"

#include "json.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace noodle::core {

double clamp_glow(double g) {
    if (!std::isfinite(g)) return std::isinf(g) && g > 0 ? Prefs::kGlowMax
                                 : std::isinf(g) ? Prefs::kGlowMin : Prefs::kGlowDefault;
    return std::clamp(g, Prefs::kGlowMin, Prefs::kGlowMax);
}

Prefs load_prefs(const std::string& file) {
    Prefs p;
    std::ifstream f(file);
    if (!f) return p;                              // first run -> defaults
    try {
        nlohmann::json j;
        f >> j;
        if (j.is_object() && j.contains("glow") && j["glow"].is_number())
            p.glow = clamp_glow(j["glow"].get<double>());
    } catch (const std::exception&) {
        return Prefs{};                            // unparseable -> defaults, never throw across the seam
    }
    return p;
}

bool save_prefs(const std::string& file, const Prefs& p) {
    try {
        fs::create_directories(fs::path(file).parent_path());
    } catch (const std::exception&) {
        return false;
    }
    nlohmann::json j;
    j["glow"] = clamp_glow(p.glow);
    std::ofstream f(file);
    if (!f) return false;
    f << j.dump(2) << "\n";
    return static_cast<bool>(f);
}

}  // namespace noodle::core
