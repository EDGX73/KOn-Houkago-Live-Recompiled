#include "native_gamepads.hpp"
#include <iostream>
#include <stdexcept>
int main(){
    using namespace kon;
    auto& hub=GamepadHub::instance();
    const GamepadHub::DeviceInfo info{"test controller",0,0,InputStyle::Xbox};
    const auto check=[](bool ok){if(!ok)throw std::runtime_error("Android input latch regression");};
    hub.clear();
    PadState a;a.valid=true;a.buttons=psp_button::circle;
    PadState b;b.valid=true;b.buttons=psp_button::triangle;
    hub.submit(1,info,a);hub.submit(2,info,b);hub.remove(1);
    check(hub.read().buttons==psp_button::triangle); // no disconnected rising edge
    hub.clear();hub.submit(1,info,a);
    a.buttons=0;a.valid=false;hub.submit(1,info,a);
    check(hub.read().buttons==psp_button::circle); // short tap still delivered once
    check(hub.read().buttons==0);
    hub.submit(2,info,b);hub.clear();
    check(hub.read().buttons==0 && hub.devices().empty()); // focus loss drops stale input
    std::cout<<"PASS Android hub: disconnect, short tap and focus reset\n";
}
