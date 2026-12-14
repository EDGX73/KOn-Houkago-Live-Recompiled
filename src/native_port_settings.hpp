#pragma once
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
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
    const auto temporary=std::filesystem::path(file).concat(".tmp");
    {std::ofstream output(temporary,std::ios::trunc);if(!output)return false;for(const auto& l:lines)output<<l<<'\n';output.flush();if(!output)return false;}
    std::filesystem::rename(temporary,file,error);return !error;
}
inline bool write_port_setting(const std::filesystem::path& file,const std::string& key,const std::string& value){
    return write_port_settings(file,{{key,value}});
}
}
