#include "native_vulkan_clear.hpp"
#include <iostream>
#include <stdexcept>
// Exercise real allocation of both descriptor sets. The ordinary CPU tests do
// not instantiate the device-local raster set and cannot detect pool exhaustion.
int main(int argc,char** argv){
    try{
        kon::NativeVulkanClear backend(false,true,argc>1?argv[1]:"");
        if(!backend.raster_supported())throw std::runtime_error("Raster backend unavailable");
        std::cout<<"PASS Vulkan storage and both descriptor sets: "<<backend.adapter()<<'\n';
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
