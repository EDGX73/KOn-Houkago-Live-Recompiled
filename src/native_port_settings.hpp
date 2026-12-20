#pragma once
#include "platform/process.hpp"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Port settings file (config/settings.ini): one `key=value` per line.  Writing
// a key keeps every other line, so separate features can share the file.
namespace kon {
inline std::optional<std::string> read_port_setting(const std::filesystem::path& file,const std::string& key){
    std::ifstream input(file);std::string line;
    while(std::getline(input,line)){
        if(!line.empty() && line.back()=='\r')line.pop_back();
        if(line.size()>key.size() && line.compare(0,key.size(),key)==0 && line[key.size()]=='=')return line.substr(key.size()+1);
    }
    return std::nullopt;
}
// Replace a group of related settings in one rename. Keep comments, unrelated
// keys and their order. As in read_port_setting, the first occurrence wins.
using PortSettings = std::map<std::string,std::string>;
inline bool write_port_settings(const std::filesystem::path& file,PortSettings changes){
    // The game, its window and the app save from different threads.
    static std::mutex writing;const std::lock_guard lock(writing);
    std::vector<std::string> lines;
    std::error_code error;
    {std::ifstream input(file);std::string line;
     if(!input && (std::filesystem::exists(file,error) || error))return false;
     while(std::getline(input,line)){
        if(!line.empty() && line.back()=='\r')line.pop_back();
        const auto sep=line.find('=');
        if(sep!=std::string::npos){
            const auto it=changes.find(line.substr(0,sep));
            if(it!=changes.end()){line=it->first+"="+it->second;changes.erase(it);}
        }
        lines.push_back(line);}
     if(input.bad())return false;}
    for(const auto& [key,value]:changes)lines.push_back(key+"="+value);
    if(!file.parent_path().empty())std::filesystem::create_directories(file.parent_path(),error);
    if(error)return false;
    static std::atomic<std::uint64_t> sequence{0};
    auto temporary=file;
    temporary+=".tmp."+std::to_string(platform::current_process_id())+"."+std::to_string(sequence.fetch_add(1,std::memory_order_relaxed));
    {std::ofstream output(temporary,std::ios::trunc);if(!output)return false;for(const auto& l:lines)output<<l<<'\n';output.flush();if(!output){output.close();std::error_code cleanup;std::filesystem::remove(temporary,cleanup);return false;}}
    std::filesystem::rename(temporary,file,error);
    if(error){std::error_code cleanup;std::filesystem::remove(temporary,cleanup);return false;}
    return true;
}
inline bool write_port_setting(const std::filesystem::path& file,const std::string& key,const std::string& value){
    return write_port_settings(file,{{key,value}});
}

enum class FpsPosition : int { TopLeft=0, TopRight=1, BottomLeft=2, BottomRight=3 };
enum class FpsSize : int { Small=0, Medium=1, Large=2 };
enum class FpsStyle : int { Clean=0, Pill=1 };

inline FpsPosition parse_fps_position(std::string_view value) noexcept {
    if(value=="top_right")return FpsPosition::TopRight;
    if(value=="bottom_left")return FpsPosition::BottomLeft;
    if(value=="bottom_right")return FpsPosition::BottomRight;
    return FpsPosition::TopLeft;
}
inline FpsSize parse_fps_size(std::string_view value) noexcept {
    if(value=="medium")return FpsSize::Medium;
    if(value=="large")return FpsSize::Large;
    return FpsSize::Small;
}
inline FpsStyle parse_fps_style(std::string_view value) noexcept {
    if(value=="pill")return FpsStyle::Pill;
    return FpsStyle::Clean;
}
inline const char* fps_position_key(FpsPosition v) noexcept {
    switch(v){case FpsPosition::TopRight:return "top_right";case FpsPosition::BottomLeft:return "bottom_left";case FpsPosition::BottomRight:return "bottom_right";default:return "top_left";}
}
inline const char* fps_size_key(FpsSize v) noexcept {
    switch(v){case FpsSize::Medium:return "medium";case FpsSize::Large:return "large";default:return "small";}
}
inline const char* fps_style_key(FpsStyle v) noexcept {
    return v==FpsStyle::Pill?"pill":"clean";
}
}
