#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace kon {
// Leave 2 GiB for the OS/game and budget 1 GiB per compiler. CPU count alone
// can start dozens of memory-heavy processes on a laptop with little free RAM.
inline unsigned native_build_workers(unsigned cpus,std::size_t jobs,std::uint64_t available){
    if(!jobs)return 0;
    constexpr std::uint64_t gib=1024ull*1024ull*1024ull;
    const auto memory=available?std::max<std::uint64_t>(1,available>2*gib?(available-2*gib)/gib:1):2;
    return static_cast<unsigned>(std::min<std::uint64_t>({std::max(1u,cpus),jobs,8,memory}));
}
}
