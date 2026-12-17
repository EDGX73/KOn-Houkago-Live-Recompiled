#include "native_gamepads.hpp"
#include <iostream>
#include <stdexcept>
int main(){
    using namespace kon;
    auto& hub=GamepadHub::instance();
    const GamepadHub::DeviceInfo info{"test controller",0,0,InputStyle::Xbox};
    const auto check=[](bool ok){if(!ok)throw std::runtime_error("Android input latch regression");};
    hub.clear();
    check(hub.style()==InputStyle::PlayStation);
    PadState a;a.valid=true;a.buttons=psp_button::circle;
    PadState b;b.valid=true;b.buttons=psp_button::triangle;
    hub.submit(1,info,a);hub.submit(2,info,b);hub.remove(1);
    check(hub.read().buttons==psp_button::triangle && hub.style()==InputStyle::Xbox); // no disconnected rising edge
    hub.submit(3,{"keyboard",0,0,InputStyle::Keyboard},a);
    check(hub.style()==InputStyle::Keyboard);
    hub.remove(3);check(hub.style()==InputStyle::Xbox);
    hub.remove(2);check(hub.style()==InputStyle::PlayStation);
    hub.clear();hub.submit(1,info,a);
    a.buttons=0;a.valid=false;hub.submit(1,info,a);
    check(hub.read().buttons==psp_button::circle); // short tap still delivered once
    check(hub.read().buttons==0);
    hub.submit(2,info,b);hub.clear();
    check(hub.read().buttons==0 && hub.devices().empty() && hub.style()==InputStyle::PlayStation);
    // Peeking does not consume a latched tap; acknowledging it prevents a second delivery.
    hub.clear();hub.submit(1,info,a);
    PadState released;released.valid=true;hub.submit(1,info,released);
    check((hub.peek().buttons&psp_button::circle)!=0); // peek sees pending tap
    check((hub.peek().buttons&psp_button::circle)!=0); // peek does not consume it
    hub.acknowledge(psp_button::circle);
    check((hub.peek().buttons&psp_button::circle)==0 && hub.read().buttons==0); // not delivered again
    std::cout<<"PASS Android hub: disconnect, short tap, peek/acknowledge and focus reset\n";
}
