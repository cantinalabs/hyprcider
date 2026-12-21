#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace hm {

// A cubic bezier from (0,0) to (1,1) with two control points, exactly as
// Hyprland's `bezier = NAME, X0, Y0, X1, Y1`. value(x) returns the eased
// progress for time fraction x in [0,1].
class Bezier {
  public:
    Bezier() = default;
    Bezier(double x0, double y0, double x1, double y1) : m_x0(x0), m_y0(y0), m_x1(x1), m_y1(y1) {}
    double value(double x) const;
    double x0() const { return m_x0; }
    double y0() const { return m_y0; }
    double x1() const { return m_x1; }
    double y1() const { return m_y1; }

  private:
    static double cubic(double a, double b, double s) { // p0=0, p3=1
        const double u = 1 - s;
        return 3 * u * u * s * a + 3 * u * s * s * b + s * s * s;
    }
    double m_x0 = 0, m_y0 = 0, m_x1 = 1, m_y1 = 1; // linear
};

// Hyprland 0.57's spring curves (hl.curve(name, { type = "spring", ... })).
struct Spring {
    double mass = 1, stiffness = 100, damping = 10;
    // Hyprland's spring runs on real time, not on `speed`: this is how long it
    // takes to settle (within 0.001 of the target, velocity under 0.001).
    double settleMs() const;
    // Eased values at n even steps over settleMs(); can overshoot past 1.
    std::vector<double> samples(size_t n) const;
};

// Hyprland's built-in curves plus the user's bezier= lines and springs.
class BezierTable {
  public:
    BezierTable() { reset(); }
    void          reset();
    void          set(const std::string& name, const Bezier& b) { m_curves[name] = b; m_springs.erase(name); }
    void          setSpring(const std::string& name, const Spring& s) { m_springs[name] = s; }
    bool          has(const std::string& name) const { return m_curves.contains(name) || m_springs.contains(name); }
    bool          isSpring(const std::string& name) const { return m_springs.contains(name); }
    const Bezier& get(const std::string& name) const;
    const Spring* spring(const std::string& name) const { auto it = m_springs.find(name); return it == m_springs.end() ? nullptr : &it->second; }
    const auto&   all() const { return m_curves; }
    const auto&   springs() const { return m_springs; }

  private:
    std::unordered_map<std::string, Bezier> m_curves;
    std::unordered_map<std::string, Spring> m_springs;
};

} // namespace hm
