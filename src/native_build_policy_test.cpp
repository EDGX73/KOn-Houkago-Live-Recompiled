#include "native_build_policy.hpp"
#include <stdexcept>
int main(){
    using kon::native_build_workers;
    constexpr auto gib=1024ull*1024ull*1024ull;
    const auto check=[](bool ok){if(!ok)throw std::runtime_error("compiler parallelism policy");};
    check(native_build_workers(16,127,4*gib)==2);
    check(native_build_workers(16,127,20*gib)==8);
    check(native_build_workers(4,127,20*gib)==4);
    check(native_build_workers(16,1,20*gib)==1);
    check(native_build_workers(0,127,gib)==1);
    check(native_build_workers(32,127,0)==2);
    check(native_build_workers(16,0,20*gib)==0);
}
