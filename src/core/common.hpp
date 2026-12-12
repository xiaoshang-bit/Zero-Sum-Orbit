#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace moonflight {
using Json = nlohmann::json;
constexpr double PI = 3.1415926535897932384626433832795;
constexpr double G0 = 9.80665;
struct Vec2d {
    double x=0,y=0;
    Vec2d operator+(Vec2d b) const { return {x+b.x,y+b.y}; }
    Vec2d operator-(Vec2d b) const { return {x-b.x,y-b.y}; }
    Vec2d operator*(double k) const { return {x*k,y*k}; }
    Vec2d operator/(double k) const { return {x/k,y/k}; }
    double length() const { return std::hypot(x,y); }
    double dot(Vec2d b) const { return x*b.x+y*b.y; }
};
inline double number(const Json& j,std::string_view key,double fallback=0) {
    auto it=j.find(key);return it!=j.end()&&it->is_number()?it->get<double>():fallback;
}
inline std::string text(const Json& j,std::string_view key,const std::string& fallback="") {
    auto it=j.find(key);return it!=j.end()&&it->is_string()?it->get<std::string>():fallback;
}
inline bool flag(const Json& j,std::string_view key,bool fallback=false) {
    auto it=j.find(key);return it!=j.end()&&it->is_boolean()?it->get<bool>():fallback;
}
inline double wrap_angle(double a) { return std::remainder(a,2*PI); }
inline Vec2d rotate(Vec2d v,double a) { return {v.x*std::cos(a)-v.y*std::sin(a),v.x*std::sin(a)+v.y*std::cos(a)}; }
inline Json read_json_file(const std::string& path) { std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot open "+path);return Json::parse(f); }
inline void write_json_file(const std::string& path,const Json& j) {std::ofstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot write "+path);f<<j.dump(2);}
}
