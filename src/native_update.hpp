#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "kon_version.h"
#include "ui_text.hpp"
#include "version_info.hpp"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
// Updates from the official GitHub releases (KON_GITHUB_REPO): the launcher
// asks GitHub for the latest release when it starts (background; offline it
// just plays), and when a newer version exists offers to install it. The
// update package (-actualizacion.zip, without the compiler) is enough when the
// toolchain did not change (manifest.json); otherwise the complete one. The
// files of the package replace the old ones; the player's data (userdata,
// config, analysis, recomp_cache) is never touched. The new launcher then
// rebuilds the game (native_build.hpp) and starts it.
// config/settings.ini: updates=0 disables the check.
//
// The same module also reads the public release list for the launcher board
// (newest first, drafts excluded, bounded responses and a local cache under
// recomp_cache/ for offline viewing). GitHub responses are untrusted data:
// they are only parsed as bounded JSON strings, never evaluated or executed.
namespace kon {
// Launcher progress (the dialog runs the download in a worker thread; the
// console installation ignores it and keeps printing as before).
enum class InstallPhase {Downloading,Extracting,Installing,Done};
using InstallProgress=std::function<void(InstallPhase,std::uint64_t,std::uint64_t)>;
inline std::wstring widen(const std::string& s){std::wstring w(MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),nullptr,0),L'\0');MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),w.data(),int(w.size()));return w;}

struct ReleaseInfo {
    std::string tag,update_url,full_url,manifest_url,notes;
    std::string name,published_at,html_url;
    std::string update_digest,full_digest;
    std::uint64_t update_size=0,full_size=0;
    bool draft=false,prerelease=false;
};

inline constexpr std::size_t kUpdateApiResponseLimit = 4u << 20;
inline constexpr std::size_t kReleaseNotesStorageLimit = 64u << 10;
inline constexpr std::size_t kReleaseListStorageLimit = 250;

inline wchar_t update_ascii_lower(wchar_t c){return c>=L'A' && c<=L'Z'?wchar_t(c-L'A'+L'a'):c;}
inline constexpr const wchar_t* kUpdateAllowedHosts[]={L"api.github.com",L"github.com",L"objects.githubusercontent.com",L"release-assets.githubusercontent.com"};
// Every update request must stay on HTTPS and on GitHub's own hosts: release
// metadata, manifests and assets are untrusted until their URL passes this.
inline bool update_url_allowed(const std::wstring& url,std::string* error=nullptr){
    const auto fail=[&](const char* message){if(error)*error=message;return false;};
    if(error)error->clear();
    const auto bad_scheme=[&]{
        if(url.size()<8)return true;
        static constexpr const wchar_t prefix[]=L"https://";
        for(std::size_t i=0;i<8;++i)if(update_ascii_lower(url[i])!=prefix[i])return true;
        return false;
    };
    if(bad_scheme())return fail(kon::tr("La actualización solo admite enlaces HTTPS de GitHub.","Updates only allow GitHub HTTPS links."));
    for(const wchar_t c:url)if(c<=0x20||c==0x7F||c==L'\\')
        return fail(kon::tr("URL de actualización no válida.","Invalid update URL."));
    {
        const auto authority_end=url.find_first_of(L"/?#",8);
        const std::wstring_view authority(url.data()+8,(authority_end==std::wstring::npos?url.size():authority_end)-8);
        if(authority.empty() || authority.find(L'@')!=std::wstring_view::npos)
            return fail(kon::tr("URL de actualización no válida.","Invalid update URL."));
    }
    URL_COMPONENTS parts{};parts.dwStructSize=sizeof parts;
    wchar_t host[256]{};parts.lpszHostName=host;parts.dwHostNameLength=256;
    if(!WinHttpCrackUrl(url.c_str(),DWORD(url.size()),0,&parts))
        return fail(kon::tr("URL de actualización no válida.","Invalid update URL."));
    if(parts.nScheme!=INTERNET_SCHEME_HTTPS||parts.nPort!=443)
        return fail(kon::tr("La actualización solo admite HTTPS en el puerto estándar.","Updates only allow HTTPS on the standard port."));
    const std::wstring_view parsed_host(host,parts.dwHostNameLength);
    bool allowed=false;
    for(const wchar_t* candidate:kUpdateAllowedHosts){
        const std::wstring_view expected(candidate);
        if(parsed_host.size()!=expected.size())continue;
        bool same=true;
        for(std::size_t i=0;i<expected.size();++i)if(update_ascii_lower(parsed_host[i])!=update_ascii_lower(expected[i])){same=false;break;}
        if(same){allowed=true;break;}
    }
    if(!allowed)return fail(kon::tr("La actualización intenta usar un servidor no permitido.","The update tries to use a server that is not allowed."));
    return true;
}
inline std::wstring resolve_update_redirect(const std::wstring& base,const std::wstring& location){
    const auto prefix=[](const std::wstring& text,const wchar_t* start){
        const std::wstring_view p(start);
        if(text.size()<p.size())return false;
        for(std::size_t i=0;i<p.size();++i)if(update_ascii_lower(text[i])!=p[i])return false;
        return true;
    };
    if(prefix(location,L"https://")||prefix(location,L"http://"))return location;
    if(location.size()>=2 && location[0]=='/' && location[1]=='/')return L"https:"+location;
    URL_COMPONENTS parts{};parts.dwStructSize=sizeof parts;
    wchar_t host[256]{},path[4096]{};std::wstring extra(4096,L'\0');
    parts.lpszHostName=host;parts.dwHostNameLength=256;
    parts.lpszUrlPath=path;parts.dwUrlPathLength=4096;
    parts.lpszExtraInfo=extra.data();parts.dwExtraInfoLength=4096;
    if(!WinHttpCrackUrl(base.c_str(),DWORD(base.size()),0,&parts))return {};
    std::wstring origin=L"https://"+std::wstring(host,parts.dwHostNameLength);
    if(parts.nPort!=443)origin+=L":"+std::to_wstring(parts.nPort);
    if(!location.empty() && location[0]=='/')return origin+location;
    std::wstring directory(path,parts.dwUrlPathLength);
    const auto slash=directory.find_last_of('/');
    if(slash!=std::wstring::npos)directory.resize(slash+1);else directory=L"/";
    return origin+directory+location;
}
inline std::wstring response_location(HINTERNET request){
    for(int attempt=0;attempt<4;++attempt){
        DWORD bytes=0;
        if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&bytes,WINHTTP_NO_HEADER_INDEX))
            if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER)return {};
        if(!bytes)return {};
        std::wstring location(bytes/sizeof(wchar_t)+1,L'\0');
        DWORD size=DWORD(location.size()*sizeof(wchar_t));
        if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,location.data(),&size,WINHTTP_NO_HEADER_INDEX)){
            if(GetLastError()==ERROR_INSUFFICIENT_BUFFER)continue;
            return {};
        }
        location.resize(size/sizeof(wchar_t));
        while(!location.empty() && location.back()==L'\0')location.pop_back();
        return location;
    }
    return {};
}

// HTTPS GET to an allowed GitHub host (follows redirects manually, so every
// hop is validated and HTTPS never downgrades to HTTP). When max_bytes is
// non-zero an oversized response is refused while reading.
inline std::string https_get(const std::wstring& input_url,DWORD timeout_ms,const std::function<void(std::uint64_t,std::uint64_t)>& progress={},std::size_t max_bytes=0){
    std::wstring url=input_url;
    for(int redirect=0;redirect<=10;++redirect){
        std::string why;
        if(!update_url_allowed(url,&why))throw std::runtime_error(why.empty()?kon::tr("URL no válida","Invalid URL"):why);
        URL_COMPONENTS parts{};parts.dwStructSize=sizeof parts;wchar_t host[256]{},path[4096]{};
        parts.lpszHostName=host;parts.dwHostNameLength=256;parts.lpszUrlPath=path;parts.dwUrlPathLength=4096;
        std::wstring extra(4096,L'\0');parts.lpszExtraInfo=extra.data();parts.dwExtraInfoLength=4096;
        if(!WinHttpCrackUrl(url.c_str(),DWORD(url.size()),0,&parts))throw std::runtime_error(kon::tr("URL no válida","Invalid URL"));
        std::wstring full_path=std::wstring(path,parts.dwUrlPathLength)+std::wstring(extra.c_str(),parts.dwExtraInfoLength);
        HINTERNET session=WinHttpOpen(L"KOnHoukagoLiveRecompiled/" KON_VERSION_WIDE,WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
        if(!session)throw std::runtime_error(kon::tr("Sin conexión","No connection"));
        WinHttpSetTimeouts(session,int(timeout_ms),int(timeout_ms),int(timeout_ms),int(timeout_ms));
        struct Close{HINTERNET h;~Close(){if(h)WinHttpCloseHandle(h);}};Close s{session};
        HINTERNET connection=WinHttpConnect(session,std::wstring(host,parts.dwHostNameLength).c_str(),parts.nPort,0);Close c{connection};
        if(!connection)throw std::runtime_error(kon::tr("Sin conexión","No connection"));
        HINTERNET request=WinHttpOpenRequest(connection,L"GET",full_path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE);Close r{request};
        if(!request)throw std::runtime_error(kon::tr("Sin conexión","No connection"));
        DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if(!WinHttpSetOption(request,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof policy))
            throw std::runtime_error(kon::tr("No se pudo preparar la conexión.","Could not prepare the connection."));
        const wchar_t* headers=L"Accept: application/vnd.github+json, application/octet-stream\r\n";
        if(!WinHttpSendRequest(request,headers,DWORD(-1),WINHTTP_NO_REQUEST_DATA,0,0,0) || !WinHttpReceiveResponse(request,nullptr))throw std::runtime_error(kon::tr("Sin conexión","No connection"));
        DWORD status=0,size=sizeof status;WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX);
        if(status==301 || status==302 || status==303 || status==307 || status==308){
            const auto location=response_location(request);
            if(location.empty())throw std::runtime_error(kon::tr("Redirección no válida.","Invalid redirect."));
            url=resolve_update_redirect(url,location);
            continue;
        }
        if(status!=200)throw std::runtime_error(std::string(kon::tr("El servidor respondió ","The server responded "))+std::to_string(status));
        std::uint64_t total=0;{wchar_t length[32]{};DWORD n=sizeof length;if(WinHttpQueryHeaders(request,WINHTTP_QUERY_CONTENT_LENGTH,WINHTTP_HEADER_NAME_BY_INDEX,length,&n,WINHTTP_NO_HEADER_INDEX))total=std::wcstoull(length,nullptr,10);}
        if(max_bytes && total>max_bytes)throw std::runtime_error(kon::tr("La respuesta es demasiado grande.","The response is too large."));
        std::string body;std::vector<char> buffer(1u<<16);
        for(DWORD read=0;;){
            if(!WinHttpReadData(request,buffer.data(),DWORD(buffer.size()),&read))throw std::runtime_error(kon::tr("Descarga interrumpida","Download interrupted"));
            if(!read)break;body.append(buffer.data(),read);if(max_bytes && body.size()>max_bytes)throw std::runtime_error(kon::tr("La respuesta es demasiado grande.","The response is too large."));if(progress)progress(body.size(),total);
        }
        if(total && body.size()!=total)throw std::runtime_error(kon::tr("Descarga incompleta","Incomplete download"));
        return body;
    }
    throw std::runtime_error(kon::tr("Demasiadas redirecciones.","Too many redirects."));
}
// The few fields needed from GitHub's JSON (kept for the manifest check and
// existing callers; release parsing below uses the bounded JSON reader).
inline std::string json_field(const std::string& json,const std::string& key,std::size_t from=0){
    const auto k=json.find("\""+key+"\"",from);if(k==std::string::npos)return {};
    const auto colon=json.find(':',k);if(colon==std::string::npos)return {};
    auto q=colon+1;while(q<json.size() && (json[q]==' ' || json[q]=='\t' || json[q]=='\r' || json[q]=='\n'))++q;
    if(q>=json.size() || json[q]!='"')return {};
    std::string out;for(auto i=q+1;i<json.size() && json[i]!='"';++i){if(json[i]=='\\' && i+1<json.size())++i;out+=json[i];}
    return out;
}
inline void append_utf8(std::string& out,std::uint32_t cp){
    if(cp<=0x7F)out+=char(cp);
    else if(cp<=0x7FF){out+=char(0xC0|(cp>>6));out+=char(0x80|(cp&0x3F));}
    else if(cp<=0xFFFF){out+=char(0xE0|(cp>>12));out+=char(0x80|((cp>>6)&0x3F));out+=char(0x80|(cp&0x3F));}
    else{out+=char(0xF0|(cp>>18));out+=char(0x80|((cp>>12)&0x3F));out+=char(0x80|((cp>>6)&0x3F));out+=char(0x80|(cp&0x3F));}
}
inline bool parse_hex4(const std::string& s,std::size_t at,std::uint32_t& value){
    if(at+4>s.size())return false;value=0;
    for(std::size_t i=0;i<4;++i){const char c=s[at+i];value<<=4;
        if(c>='0' && c<='9')value|=std::uint32_t(c-'0');
        else if(c>='a' && c<='f')value|=std::uint32_t(c-'a'+10);
        else if(c>='A' && c<='F')value|=std::uint32_t(c-'A'+10);
        else return false;
    }
    return true;
}
// GitHub release notes (body): decodes \n and \uXXXX so the launcher can show
// short notes. json_field stays byte-for-byte for tags and URLs.
inline std::string json_text_field(const std::string& json,const std::string& key,std::size_t from=0){
    const auto k=json.find("\""+key+"\"",from);if(k==std::string::npos)return {};
    const auto colon=json.find(':',k);if(colon==std::string::npos)return {};
    auto q=colon+1;while(q<json.size() && (json[q]==' ' || json[q]=='\t' || json[q]=='\r' || json[q]=='\n'))++q;
    if(q>=json.size() || json[q]!='"')return {};  // body: null
    std::string out;
    for(std::size_t i=q+1;i<json.size();++i){
        const char c=json[i];
        if(c=='"')break;
        if(c!='\\'){out+=c;continue;}
        if(++i>=json.size())break;
        const char e=json[i];
        if(e=='u'){
            std::uint32_t cp=0;
            if(!parse_hex4(json,i+1,cp)){out+="\\u";continue;}
            i+=4;
            if(cp>=0xD800 && cp<=0xDBFF && i+6<json.size() && json[i+1]=='\\' && json[i+2]=='u'){
                std::uint32_t low=0;
                if(parse_hex4(json,i+3,low) && low>=0xDC00 && low<=0xDFFF){cp=0x10000+((cp-0xD800)<<10)+(low-0xDC00);i+=6;}
            }
            append_utf8(out,cp);continue;
        }
        switch(e){
            case 'n':out+='\n';break;case 'r':out+='\r';break;case 't':out+='\t';break;
            case 'b':out+='\b';break;case 'f':out+='\f';break;
            default:out+=e;  // \" \\ \/ and anything else
        }
    }
    return out;
}

// Small bounded JSON reader (RFC 8259 subset: enough for GitHub releases).
// Depth and input size are limited; malformed content simply fails the parse.
namespace update_json {
struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind=Kind::Null;
    bool boolean=false;
    std::string text;
    std::vector<Value> array;
    std::vector<std::pair<std::string,Value>> object;
    const Value* get(std::string_view key)const{
        for(const auto& kv:object)if(kv.first==key)return &kv.second;
        return nullptr;
    }
    std::string string_or_empty()const{return kind==Kind::String?text:std::string{};}
    bool bool_or(bool fallback=false)const{return kind==Kind::Bool?boolean:fallback;}
    std::uint64_t uint_or(std::uint64_t fallback=0)const{
        if(kind!=Kind::Number || text.empty())return fallback;
        std::uint64_t value=0;
        for(const char c:text){
            if(c<'0' || c>'9')return fallback;
            if(value>(~std::uint64_t(0)-9u)/10u)return fallback;
            value=value*10u+unsigned(c-'0');
        }
        return value;
    }
};
class Parser {
public:
    explicit Parser(std::string_view input):s(input){}
    std::optional<Value> run(){
        ws();auto value=parse_value(0);ws();
        if(!value || i!=s.size())return std::nullopt;
        return value;
    }
private:
    std::string_view s;std::size_t i=0;
    void ws(){while(i<s.size() && (s[i]==' ' || s[i]=='\t' || s[i]=='\r' || s[i]=='\n'))++i;}
    bool literal(std::string_view word){
        if(s.substr(i,word.size())!=word)return false;
        i+=word.size();return true;
    }
    bool hex(std::uint32_t& cp,std::size_t at,std::size_t count)const{
        if(at+count>s.size())return false;cp=0;
        for(std::size_t k=0;k<count;++k){
            const char h=s[at+k];cp<<=4;
            if(h>='0' && h<='9')cp|=std::uint32_t(h-'0');
            else if(h>='a' && h<='f')cp|=std::uint32_t(h-'a'+10);
            else if(h>='A' && h<='F')cp|=std::uint32_t(h-'A'+10);
            else return false;
        }
        return true;
    }
    bool string_value(std::string& out){
        if(i>=s.size() || s[i]!='"')return false;++i;
        while(i<s.size()){
            const unsigned char c=static_cast<unsigned char>(s[i++]);
            if(c=='"')return true;
            if(c<0x20)return false;
            if(c!='\\'){out+=char(c);continue;}
            if(i>=s.size())return false;
            const char e=s[i++];
            switch(e){
                case '"':out+='"';break;case '\\':out+='\\';break;case '/':out+='/';break;
                case 'b':out+='\b';break;case 'f':out+='\f';break;case 'n':out+='\n';break;
                case 'r':out+='\r';break;case 't':out+='\t';break;
                case 'u':{
                    std::uint32_t cp=0;
                    if(!hex(cp,i,4))return false;
                    i+=4;
                    if(cp>=0xD800 && cp<=0xDBFF && i+6<=s.size() && s[i]=='\\' && s[i+1]=='u'){
                        std::uint32_t low=0;
                        if(hex(low,i+2,4) && low>=0xDC00 && low<=0xDFFF){cp=0x10000+((cp-0xD800)<<10)+(low-0xDC00);i+=6;}
                    }
                    append_utf8(out,cp);break;
                }
                default:return false;
            }
        }
        return false;
    }
    bool number_value(std::string& out){
        const auto start=i;
        if(i<s.size() && s[i]=='-')++i;
        if(i>=s.size())return false;
        if(s[i]=='0')++i;
        else if(s[i]>='1' && s[i]<='9'){while(i<s.size() && s[i]>='0' && s[i]<='9')++i;}
        else return false;
        if(i<s.size() && s[i]=='.'){
            ++i;if(i>=s.size() || s[i]<'0' || s[i]>'9')return false;
            while(i<s.size() && s[i]>='0' && s[i]<='9')++i;
        }
        if(i<s.size() && (s[i]=='e' || s[i]=='E')){
            ++i;if(i<s.size() && (s[i]=='+' || s[i]=='-'))++i;
            if(i>=s.size() || s[i]<'0' || s[i]>'9')return false;
            while(i<s.size() && s[i]>='0' && s[i]<='9')++i;
        }
        out.assign(s.substr(start,i-start));return true;
    }
    std::optional<Value> parse_value(int depth){
        if(depth>64)return std::nullopt;
        ws();if(i>=s.size())return std::nullopt;
        const char c=s[i];
        Value value;
        if(c=='n'){if(!literal("null"))return std::nullopt;value.kind=Value::Kind::Null;return value;}
        if(c=='t'){if(!literal("true"))return std::nullopt;value.kind=Value::Kind::Bool;value.boolean=true;return value;}
        if(c=='f'){if(!literal("false"))return std::nullopt;value.kind=Value::Kind::Bool;return value;}
        if(c=='"'){value.kind=Value::Kind::String;if(!string_value(value.text))return std::nullopt;return value;}
        if(c=='-' || (c>='0' && c<='9')){value.kind=Value::Kind::Number;if(!number_value(value.text))return std::nullopt;return value;}
        if(c=='['){
            value.kind=Value::Kind::Array;++i;ws();
            if(i<s.size() && s[i]==']'){++i;return value;}
            for(;;){
                ws();auto element=parse_value(depth+1);if(!element)return std::nullopt;
                value.array.push_back(std::move(*element));ws();
                if(i<s.size() && s[i]==','){++i;continue;}
                if(i<s.size() && s[i]==']'){++i;return value;}
                return std::nullopt;
            }
        }
        if(c=='{'){
            value.kind=Value::Kind::Object;++i;ws();
            if(i<s.size() && s[i]=='}'){++i;return value;}
            for(;;){
                ws();std::string key;if(!string_value(key))return std::nullopt;
                ws();if(i>=s.size() || s[i]!=':')return std::nullopt;++i;
                ws();auto field=parse_value(depth+1);if(!field)return std::nullopt;
                value.object.emplace_back(std::move(key),std::move(*field));ws();
                if(i<s.size() && s[i]==','){++i;continue;}
                if(i<s.size() && s[i]=='}'){++i;return value;}
                return std::nullopt;
            }
        }
        return std::nullopt;
    }
};
inline std::optional<Value> parse(std::string_view text){(void)sizeof(text);Parser parser(text);return parser.run();}
} // namespace update_json

inline std::string limit_utf8(std::string text,std::size_t max_bytes){
    if(text.size()<=max_bytes)return text;
    std::size_t cut=max_bytes;
    while(cut>0 && (static_cast<unsigned char>(text[cut]) & 0xC0u)==0x80u)--cut;
    text.resize(cut);return text;
}
inline ReleaseInfo release_from_json(const update_json::Value& object){
    ReleaseInfo info;
    if(object.kind!=update_json::Value::Kind::Object)return info;
    auto str=[&](const char* key,std::size_t limit){
        const auto* value=object.get(key);
        return limit_utf8(value?value->string_or_empty():std::string{},limit);
    };
    info.tag=str("tag_name",128);
    info.name=str("name",512);
    info.notes=str("body",kReleaseNotesStorageLimit);
    info.html_url=str("html_url",2048);
    info.published_at=str("published_at",64);
    if(info.published_at.empty())info.published_at=str("created_at",64);
    if(const auto* value=object.get("draft"))info.draft=value->bool_or(false);
    if(const auto* value=object.get("prerelease"))info.prerelease=value->bool_or(false);
    if(const auto* assets=object.get("assets");assets && assets->kind==update_json::Value::Kind::Array){
        for(const auto& asset:assets->array){
            if(asset.kind!=update_json::Value::Kind::Object)continue;
            const auto* url_value=asset.get("browser_download_url");
            const auto* name_value=asset.get("name");
            const auto* size_value=asset.get("size");
            const auto* digest_value=asset.get("digest");
            const auto url=limit_utf8(url_value?url_value->string_or_empty():std::string{},2048);
            const auto name=limit_utf8(name_value?name_value->string_or_empty():std::string{},512);
            const auto digest=limit_utf8(digest_value?digest_value->string_or_empty():std::string{},128);
            const auto size=size_value?size_value->uint_or(0):std::uint64_t(0);
            if(url.ends_with("-actualizacion.zip") || (url.empty() && name.ends_with("-actualizacion.zip"))){
                info.update_url=url.empty()?name:url;info.update_size=size;info.update_digest=digest;
            }else if(url.ends_with("-windows.zip") || (url.empty() && name.ends_with("-windows.zip"))){
                info.full_url=url.empty()?name:url;info.full_size=size;info.full_digest=digest;
            }else if(url.ends_with("manifest.json") || (url.empty() && name=="manifest.json")){
                info.manifest_url=url.empty()?name:url;
            }
        }
    }
    return info;
}
inline void sort_releases(std::vector<ReleaseInfo>& releases){
    std::stable_sort(releases.begin(),releases.end(),[](const ReleaseInfo& a,const ReleaseInfo& b){
        if(a.published_at!=b.published_at){
            if(a.published_at.empty())return false;
            if(b.published_at.empty())return true;
            return a.published_at>b.published_at;  // ISO 8601 UTC sorts chronologically
        }
        const auto va=Version::parse(a.tag),vb=Version::parse(b.tag);
        if(va && vb){if(!(*va==*vb))return *vb<*va;}
        else if(va)return true;
        else if(vb)return false;
        return a.tag>b.tag;
    });
}
inline std::optional<std::vector<ReleaseInfo>> releases_from_json(std::string_view json){
    auto parsed=update_json::parse(json);
    if(!parsed)return std::nullopt;
    std::vector<ReleaseInfo> out;
    const auto add=[&](const update_json::Value& value){
        if(value.kind!=update_json::Value::Kind::Object)return;
        auto info=release_from_json(value);
        if(info.draft || info.tag.empty())return;
        out.push_back(std::move(info));
    };
    if(parsed->kind==update_json::Value::Kind::Array){
        for(const auto& value:parsed->array)add(value);
    }else if(parsed->kind==update_json::Value::Kind::Object){
        add(*parsed);
    }else return std::nullopt;
    sort_releases(out);
    if(out.size()>kReleaseListStorageLimit)out.resize(kReleaseListStorageLimit);
    return out;
}
inline std::optional<ReleaseInfo> latest_release(DWORD timeout_ms=3000,std::wstring* error=nullptr){
    if(error)error->clear();
    const std::string repo=KON_GITHUB_REPO;
    // Tests: KON_UPDATE_API points to a local copy of the release JSON.
    const wchar_t* api=_wgetenv(L"KON_UPDATE_API");
    if(repo.empty() && !api){if(error)*error=kon::tr(L"Las actualizaciones no están configuradas.",L"Updates are not configured.");return std::nullopt;}
    try{
        const auto json=https_get(api?std::wstring(api):L"https://api.github.com/repos/"+std::wstring(repo.begin(),repo.end())+L"/releases/latest",timeout_ms,{},kUpdateApiResponseLimit);
        auto parsed=update_json::parse(json);
        if(!parsed){if(error)*error=kon::tr(L"La respuesta de GitHub no es válida.",L"GitHub's response is invalid.");return std::nullopt;}
        ReleaseInfo info;
        if(parsed->kind==update_json::Value::Kind::Array){
            auto list=releases_from_json(json);
            bool found=false;
            if(list)for(const auto& candidate:*list){
                if(candidate.draft || candidate.prerelease)continue;
                info=candidate;found=true;break;
            }
            if(!found){if(error)*error=kon::tr(L"La respuesta no incluye un paquete completo de la versión.",L"The response does not include a full package for this version.");return std::nullopt;}
        }else{
            info=release_from_json(*parsed);
            if(info.draft || info.prerelease){if(error)*error=kon::tr(L"La versión publicada es un borrador o pre-release.",L"The published version is a draft or pre-release.");return std::nullopt;}
        }
        if(info.tag.empty() || info.full_url.empty()){if(error)*error=kon::tr(L"La respuesta no incluye un paquete completo de la versión.",L"The response does not include a full package for this version.");return std::nullopt;}
        return info;
    }catch(const std::exception& e){if(error)*error=widen(e.what());return std::nullopt;}
    catch(...){if(error)*error=kon::tr(L"No se pudo comprobar la actualización.",L"Could not check for updates.");return std::nullopt;}
}

inline std::filesystem::path release_cache_file(const std::filesystem::path& root){
    return root/"recomp_cache"/"actualizaciones_cache.txt";
}
inline std::string cache_escape(std::string_view text){
    std::string out;out.reserve(text.size());
    for(const char c:text){
        if(c=='\\')out+="\\\\";
        else if(c=='\n')out+="\\n";
        else if(c=='\r')out+="\\r";
        else if(c=='\t')out+="\\t";
        else out+=c;
    }
    return out;
}
inline std::optional<std::string> cache_unescape(std::string_view text){
    std::string out;out.reserve(text.size());
    for(std::size_t i=0;i<text.size();++i){
        const char c=text[i];
        if(c!='\\'){out+=c;continue;}
        if(++i>=text.size())return std::nullopt;
        const char e=text[i];
        if(e=='\\')out+='\\';
        else if(e=='n')out+='\n';
        else if(e=='r')out+='\r';
        else if(e=='t')out+='\t';
        else return std::nullopt;
    }
    return out;
}
inline std::uint64_t parse_u64(std::string_view text){
    if(text.empty())return 0;
    std::uint64_t value=0;
    for(const char c:text){
        if(c<'0' || c>'9')return 0;
        if(value>(~std::uint64_t(0)-9u)/10u)return 0;
        value=value*10u+unsigned(c-'0');
    }
    return value;
}
inline bool save_release_cache(const std::filesystem::path& root,const std::vector<ReleaseInfo>& releases){
    if(releases.size()>kReleaseListStorageLimit)return false;
    std::string body="KON_RELEASES 1\n";
    for(const auto& release:releases){
        if(release.draft)continue;
        body+="BEGIN\n";
        body+="tag="+cache_escape(release.tag)+"\n";
        body+="name="+cache_escape(release.name)+"\n";
        body+="published="+cache_escape(release.published_at)+"\n";
        body+="html="+cache_escape(release.html_url)+"\n";
        body+="update_url="+cache_escape(release.update_url)+"\n";
        body+="full_url="+cache_escape(release.full_url)+"\n";
        body+="manifest_url="+cache_escape(release.manifest_url)+"\n";
        body+="update_size="+std::to_string(release.update_size)+"\n";
        body+="full_size="+std::to_string(release.full_size)+"\n";
        body+="notes="+cache_escape(limit_utf8(release.notes,kReleaseNotesStorageLimit))+"\n";
        body+="END\n";
    }
    const auto file=release_cache_file(root);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(),ec);
    if(ec)return false;
    static std::atomic<std::uint64_t> sequence{0};
    auto temporary=file;
    temporary+=L".tmp."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(sequence.fetch_add(1,std::memory_order_relaxed));
    {
        std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
        if(!output)return false;
        output.write(body.data(),std::streamsize(body.size()));
        output.flush();
        if(!output){output.close();std::filesystem::remove(temporary,ec);return false;}
    }
    std::filesystem::rename(temporary,file,ec);
    if(ec){std::filesystem::remove(temporary,ec);return false;}
    return true;
}
inline std::vector<ReleaseInfo> load_release_cache(const std::filesystem::path& root){
    std::vector<ReleaseInfo> out;
    const auto cache=release_cache_file(root);
    std::error_code size_ec;
    const auto size=std::filesystem::file_size(cache,size_ec);
    if(size_ec || size>(8u<<20))return out;
    std::ifstream input(cache,std::ios::binary);
    if(!input)return out;
    std::string line;
    std::getline(input,line);
    if(!line.empty() && line.back()=='\r')line.pop_back();
    if(line!="KON_RELEASES 1")return out;
    ReleaseInfo current;
    bool inside=false;
    const auto finish=[&](){
        if(inside && !current.tag.empty() && !current.draft && out.size()<kReleaseListStorageLimit)out.push_back(current);
        current=ReleaseInfo{};inside=false;
    };
    while(std::getline(input,line)){
        if(!line.empty() && line.back()=='\r')line.pop_back();
        if(line=="BEGIN"){finish();inside=true;current=ReleaseInfo{};continue;}
        if(line=="END"){finish();continue;}
        if(!inside)continue;
        const auto eq=line.find('=');
        if(eq==std::string::npos)continue;
        auto value=cache_unescape(std::string_view(line).substr(eq+1));
        if(!value)continue;
        const auto key=std::string_view(line).substr(0,eq);
        if(key=="tag")current.tag=*value;
        else if(key=="name")current.name=*value;
        else if(key=="published")current.published_at=*value;
        else if(key=="html")current.html_url=*value;
        else if(key=="update_url")current.update_url=*value;
        else if(key=="full_url")current.full_url=*value;
        else if(key=="manifest_url")current.manifest_url=*value;
        else if(key=="update_size")current.update_size=parse_u64(*value);
        else if(key=="full_size")current.full_size=parse_u64(*value);
        else if(key=="notes")current.notes=limit_utf8(*value,kReleaseNotesStorageLimit);
    }
    finish();
    sort_releases(out);
    return out;
}
struct ReleaseList {
    std::vector<ReleaseInfo> releases;
    bool ok=false;
    bool from_cache=false;
    std::wstring error;
};
inline std::wstring release_list_url(int page){
    const std::string repo=KON_GITHUB_REPO;
    return L"https://api.github.com/repos/"+std::wstring(repo.begin(),repo.end())+L"/releases?per_page=50&page="+std::to_wstring(page);
}
// Reads release pages (1..5, 50 per page). A failure after at least one page
// keeps the pages already read instead of discarding the whole response.
inline std::vector<ReleaseInfo> fetch_release_pages(const std::function<std::string(int)>& fetch_page, bool* partial = nullptr) {
    if (partial) *partial = false;
    std::vector<ReleaseInfo> all;
    for (int page = 1; page <= 5; ++page) {
        try {
            const auto json = fetch_page(page);
            auto parsed = releases_from_json(json);
            if (!parsed) throw std::runtime_error(kon::tr("La respuesta de GitHub no es válida.","GitHub's response is invalid."));
            const auto received = parsed->size();
            all.insert(all.end(), std::make_move_iterator(parsed->begin()), std::make_move_iterator(parsed->end()));
            if (received < 50) break;
        } catch (...) {
            if (page == 1 || all.empty()) throw;
            if (partial) *partial = true;
            break;
        }
    }
    return all;
}
// Fetch all published releases (newest first, drafts excluded, at most 5
// pages of 50 = 250 entries). KON_UPDATE_API overrides the first URL for tests.
// A later-page failure keeps the pages already read; if nothing could be read,
// the saved cache is returned instead.
inline ReleaseList fetch_release_list(const std::filesystem::path& root,DWORD timeout_ms=5000){
    ReleaseList result;
    try{
        std::vector<ReleaseInfo> all;
        const wchar_t* api=_wgetenv(L"KON_UPDATE_API");
        if(api && *api){
            const auto json=https_get(api,timeout_ms,{},kUpdateApiResponseLimit);
            auto parsed=releases_from_json(json);
            if(!parsed)throw std::runtime_error(kon::tr("La respuesta de GitHub no es válida.","GitHub's response is invalid."));
            all=std::move(*parsed);
        }else{
            if(std::string(KON_GITHUB_REPO).empty())throw std::runtime_error(kon::tr("Las actualizaciones no están configuradas.","Updates are not configured."));
            all=fetch_release_pages([timeout_ms](int page){
                return https_get(release_list_url(page),timeout_ms,{},kUpdateApiResponseLimit);
            });
        }
        sort_releases(all);
        if(all.size()>kReleaseListStorageLimit)all.resize(kReleaseListStorageLimit);
        result.releases=all;
        save_release_cache(root,all);
        result.ok=true;
        return result;
    }catch(const std::exception& e){
        result.error=widen(e.what());
    }catch(...){
        result.error=kon::tr(L"No se pudo consultar la lista de versiones.",L"Could not fetch the release list.");
    }
    auto cached=load_release_cache(root);
    if(!cached.empty()){
        result.releases=std::move(cached);
        result.ok=true;
        result.from_cache=true;
        result.error.clear();
        return result;
    }
    if(result.error.empty())result.error=kon::tr(L"Sin conexión",L"No connection");
    return result;
}

// Both the package and the rollback directory live on the installation volume.
inline void check_update_path(const std::filesystem::path& path) {
    const auto flags = GetFileAttributesW(path.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return;
        throw std::system_error(error, std::system_category(), "Cannot inspect update path");
    }
    if (flags & FILE_ATTRIBUTE_REPARSE_POINT)
        throw std::runtime_error(kon::tr("La actualización no admite enlaces ni uniones de directorios.","Updates do not support directory links or junctions."));
}

// Errors that may have left some files changed (pending marker or failed rollback).
class UpdatePartialError : public std::runtime_error {
public:
    explicit UpdatePartialError(const std::string& message) : std::runtime_error(message) {}
    explicit UpdatePartialError(const char* message) : std::runtime_error(message) {}
};

inline std::string update_sha256_hex(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[32]{};
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        throw std::runtime_error(kon::tr("SHA-256 no disponible", "SHA-256 unavailable"));
    LONG status = BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
    if (!status) {
        const auto* p = reinterpret_cast<const unsigned char*>(data.data());
        std::size_t left = data.size();
        while (!status && left) {
            const ULONG n = ULONG(std::min<std::size_t>(left, 1u << 30));
            status = BCryptHashData(hash, const_cast<PUCHAR>(p), n, 0);
            p += n; left -= n;
        }
        if (!status) status = BCryptFinishHash(hash, digest, 32, 0);
    }
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (status) throw std::runtime_error(kon::tr("No se pudo calcular SHA-256", "Could not compute SHA-256"));
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (unsigned char byte : digest) { out += hex[byte >> 4]; out += hex[byte & 15]; }
    return out;
}
// Verify the downloaded package before touching the installation. GitHub's
// asset digest ("sha256:...") wins when present; otherwise (or additionally)
// the published size must match.
inline void verify_update_package(const std::string& package, const std::string& digest, std::uint64_t published_size) {
    if (published_size && package.size() != published_size)
        throw std::runtime_error(kon::tr("El paquete descargado no coincide con el tamaño publicado. Vuelve a intentarlo.",
            "The downloaded package does not match the published size. Try again."));
    if (digest.empty()) return;
    constexpr std::string_view prefix = "sha256:";
    const auto mismatch = [] {
        return std::runtime_error(kon::tr("El paquete descargado no coincide con el resumen SHA-256 publicado. Vuelve a intentarlo.",
            "The downloaded package does not match the published SHA-256 digest. Try again."));
    };
    if (digest.size() != prefix.size() + 64) throw mismatch();
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(digest[i])) != prefix[i]) throw mismatch();
    std::string expected = digest.substr(prefix.size());
    for (char& c : expected) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) throw mismatch();
    }
    if (update_sha256_hex(package) != expected) throw mismatch();
}

inline void apply_update_files(const std::filesystem::path& root, const std::filesystem::path& package,
                               const std::filesystem::path& backup, const InstallProgress& progress = {}) {
    namespace fs = std::filesystem;
    struct Change {
        fs::path from, to, previous;
        bool saved = false;
        bool installed = false;
    };
    check_update_path(package);
    std::vector<Change> files;
    for (const auto& entry : fs::recursive_directory_iterator(package)) {
        check_update_path(entry.path());
        if (entry.is_directory()) continue;
        if (!entry.is_regular_file()) throw std::runtime_error(kon::tr("Archivo de actualización no válido.","Invalid update file."));
        auto rel = entry.path().lexically_relative(package);
        const auto first = *rel.begin();
        if (first.empty() || first == ".." || rel.is_absolute())
            throw std::runtime_error(kon::tr("Ruta de actualización no válida.","Invalid update path."));
        const auto matches = [&](const wchar_t* name) { return !_wcsicmp(first.c_str(), name); };
        if (matches(L"config") || matches(L"userdata") || matches(L"analysis") ||
            matches(L"recomp_cache") || matches(L"mods")) continue;
        if (matches(L"assets") && rel.has_parent_path() && !_wcsicmp(std::next(rel.begin())->c_str(), L"locales")) continue;
        fs::path to = root;
        for (const auto& component : rel) {
            to /= component;
            check_update_path(to);
        }
        if (fs::exists(to) && !fs::is_regular_file(to))
            throw std::runtime_error(kon::tr("El destino de la actualización no es un archivo.","The update destination is not a file."));
        files.push_back({entry.path(), to, backup / rel});
    }
    const auto in_progress = backup.parent_path() / "in_progress.marker";
    if (files.empty() || fs::exists(in_progress) || !fs::create_directory(backup))
        throw std::runtime_error(kon::tr("Paquete vacío o copia de recuperación pendiente.","Empty package or pending recovery backup."));
    try {
        {
            std::ofstream marker(in_progress, std::ios::binary | std::ios::trunc);
            marker << "updating\n";
            marker.flush();
            if (!marker) throw std::runtime_error(kon::tr("No se pudo marcar el inicio de la actualización.","Could not mark the start of the update."));
        }
        std::uint64_t copied = 0;
        if (progress) progress(InstallPhase::Installing, 0, files.size());
        for (auto& file : files) {
            fs::create_directories(file.to.parent_path());
            if (fs::exists(file.to)) {
                fs::create_directories(file.previous.parent_path());
                // Windows permits a running launcher to be renamed.
                fs::rename(file.to, file.previous);
                file.saved = true;
            }
            fs::rename(file.from, file.to);
            file.installed = true;
            if (progress) progress(InstallPhase::Installing, ++copied, files.size());
        }
        // Leave `backup` in place (Windows forbids renaming a directory that
        // holds a mapped running executable) and clear the in-progress marker.
        std::error_code marker_ec;
        fs::remove(in_progress, marker_ec);
        if (marker_ec) throw std::system_error(marker_ec, kon::tr("No se pudo cerrar el marcador de actualización.","Could not close the update marker."));
    } catch (...) {
        bool restored = true;
        for (auto it = files.rbegin(); it != files.rend(); ++it) {
            std::error_code error;
            if (it->installed) fs::rename(it->to, it->from, error);
            if (!error && it->saved) fs::rename(it->previous, it->to, error);
            if (error) restored = false;
        }
        if (!restored)
            throw UpdatePartialError(kon::tr("Reversión incompleta. Conserva recomp_cache/actualizacion/previous.","Incomplete rollback. Keep recomp_cache/actualizacion/previous."));
        std::error_code cleanup;
        fs::remove_all(backup, cleanup);
        fs::remove(in_progress, cleanup);
        throw;
    }
}

// Serializes updates across launcher instances in this user session.
class UpdateInstallLock {
    HANDLE handle_=nullptr;
public:
    UpdateInstallLock(){
        handle_=CreateMutexW(nullptr,FALSE,L"Local\\KOnRecompiledUpdateInstall");
        if(!handle_)throw std::runtime_error(kon::tr("No se pudo preparar la actualización.","Could not prepare the update."));
        const DWORD result=WaitForSingleObject(handle_,0);
        if(result!=WAIT_OBJECT_0 && result!=WAIT_ABANDONED){
            CloseHandle(handle_);handle_=nullptr;
            throw std::runtime_error(result==WAIT_TIMEOUT
                ?kon::tr("Ya hay otra actualización en curso. Espera a que termine.","Another update is already running. Wait for it to finish.")
                :kon::tr("No se pudo preparar la actualización.","Could not prepare the update."));
        }
    }
    ~UpdateInstallLock(){if(handle_){ReleaseMutex(handle_);CloseHandle(handle_);}}
    UpdateInstallLock(const UpdateInstallLock&)=delete;
    UpdateInstallLock& operator=(const UpdateInstallLock&)=delete;
};

// Downloads and installs the release over this installation; returns true when
// the new launcher has to be started. `progress` is optional: the console
// installation prints as before and the launcher's dialog uses it to update
// its worker-thread progress without blocking the window.
inline bool install_update(const std::filesystem::path& root,const ReleaseInfo& info,const InstallProgress& progress={}){
    UpdateInstallLock install_lock;
    const auto work = root / "recomp_cache" / "actualizacion";
    const auto backup = work / "previous";
    const auto in_progress = work / "in_progress.marker";
    const auto extracted = work / "extracted";
    check_update_path(work.parent_path());
    check_update_path(work);
    check_update_path(backup);
    if (std::filesystem::exists(in_progress))
        throw UpdatePartialError(kon::tr("Hay una actualización interrumpida. Conserva recomp_cache/actualizacion/previous.","An update was interrupted. Keep recomp_cache/actualizacion/previous."));
    std::filesystem::remove_all(work);
    std::filesystem::create_directories(extracted);
    // The small package when the compiler and Python are the same.
    std::string url=info.full_url,digest=info.full_digest;
    std::uint64_t published_size=info.full_size;
    if(!info.update_url.empty() && !info.manifest_url.empty())try{
        const auto remote=https_get(widen(info.manifest_url),10000,{},kUpdateApiResponseLimit);
        std::ifstream in(root/"manifest.json",std::ios::binary);std::string local((std::istreambuf_iterator<char>(in)),{});
        const auto toolchain=json_field(remote,"toolchain");
        if(!toolchain.empty() && !local.empty() && toolchain==json_field(local,"toolchain")){
            url=info.update_url;digest=info.update_digest;published_size=info.update_size;
        }
    }catch(const std::exception&){}
    const bool console=!progress;  // console mode keeps its messages; the dialog has its own progress
    if(console)std::cout<<kon::tr("Descargando ","Downloading ")<<info.tag<<"...\n"<<std::flush;
    if(progress)progress(InstallPhase::Downloading,0,0);
    std::uint64_t last_reported=~0ull;
    const auto zip=https_get(widen(url),30000,[&](std::uint64_t done,std::uint64_t total){
        if(progress)progress(InstallPhase::Downloading,done,total);
        if(!console)return;
        const auto mb=done>>20;if(mb==last_reported)return;last_reported=mb;
        std::cout<<"\r  "<<mb<<" MB"<<(total?std::string(kon::tr(" de "," of "))+std::to_string(total>>20)+" MB":"")<<"   "<<std::flush;});
    if(console)std::cout<<"\n";
    try {
        verify_update_package(zip,digest,published_size);
    } catch (...) {
        std::error_code cleanup;
        std::filesystem::remove_all(work,cleanup);
        throw;
    }
    const auto archive=work/"paquete.zip";{std::ofstream out(archive,std::ios::binary);out.write(zip.data(),std::streamsize(zip.size()));out.flush();out.close();if(!out)throw std::runtime_error(kon::tr("No hay espacio para la actualización. Libera espacio en el disco y vuelve a intentarlo","Not enough space for the update. Free disk space and try again"));}
    // Windows 10 and 11 include tar, which extracts zip files.
    if(progress)progress(InstallPhase::Extracting,0,0);
    wchar_t system[MAX_PATH]{};GetSystemDirectoryW(system,MAX_PATH);
    std::wstring command=L"\""+std::wstring(system)+L"\\tar.exe\" -xf \""+archive.wstring()+L"\" -C \""+extracted.wstring()+L"\"";
    STARTUPINFOW si{};si.cb=sizeof si;PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))throw std::runtime_error(kon::tr("No se pudo descomprimir la actualización. Vuelve a intentarlo","Could not extract the update. Try again"));
    WaitForSingleObject(pi.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
    if(code)throw std::runtime_error(kon::tr("No se pudo descomprimir la actualización. Vuelve a intentarlo","Could not extract the update. Try again"));
    std::filesystem::path package;
    for(const auto& e:std::filesystem::directory_iterator(extracted))if(e.is_directory() && std::filesystem::is_regular_file(e.path()/"manifest.json"))package=e.path();
    if(package.empty())throw std::runtime_error(kon::tr("El paquete descargado no es válido. Vuelve a intentarlo","The downloaded package is invalid. Try again"));
    if(console)std::cout<<kon::tr("Instalando...\n","Installing...\n")<<std::flush;
    apply_update_files(root, package, backup, progress);
    // The old launcher may stay locked until this process exits.
    std::error_code cleanup;
    std::filesystem::remove_all(work, cleanup);
    if(progress)progress(InstallPhase::Done,0,0);
    if(console)std::cout<<kon::tr("Actualizado a ","Updated to ")<<info.tag<<".\n"<<std::flush;
    return true;
}
} // namespace kon
