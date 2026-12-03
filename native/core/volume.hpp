#pragma once
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
namespace dicomnav {
inline std::optional<uint64_t> volume_bytes(uint64_t x,uint64_t y,uint64_t z,uint64_t b) {
 uint64_t n=1;
 for(auto v : {x,y,z,b}) { if(!v || n>std::numeric_limits<uint64_t>::max()/v) return std::nullopt; n*=v; }
 return n;
}
}
