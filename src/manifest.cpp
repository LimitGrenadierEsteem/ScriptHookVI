#include "manifest.h"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cctype>
#include <limits>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>
namespace sunward {
namespace fs=std::filesystem;
using Json=nlohmann::json;
static void require(bool v,const char* why){if(!v)throw std::runtime_error(why);}
// Diagnostic labels are filenames/validated IDs, never the source JSON. Keep
// one bounded line even if a filename contains control characters or is long.
static std::string diagnostic_label(const fs::path& file){
    std::string name;
    try { name=file.filename().u8string(); }
    catch (...) { return "<unprintable sidecar>"; }
    for(auto& c:name)if(static_cast<unsigned char>(c)<0x20||c==0x7f)c='?';
    constexpr size_t limit=192;
    if(name.size()>limit){
        size_t end=limit;
        while(end>0&&(static_cast<unsigned char>(name[end])&0xc0)==0x80)--end;
        name.resize(end);name+="...";
    }
    return name;
}
static std::runtime_error sidecar_error(const fs::path& file,const std::string& reason){
    return std::runtime_error("sidecar '"+diagnostic_label(file)+"': "+reason);
}
static fs::path sidecar_path(const fs::path& module){auto file=module;file+=L".json";return file;}
static std::runtime_error module_error(const ScriptSpec& spec,const std::string& reason){
    return sidecar_error(sidecar_path(spec.path),reason);
}
static bool token(const std::string& s){
    return !s.empty()&&s.size()<=128&&std::all_of(s.begin(),s.end(),[](unsigned char c){
        return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.';
    });
}
struct NumericVersion { uint32_t major=0, minor=0, patch=0; };
struct DependencyVersion { uint32_t major=0, min_minor=0; };
static bool numeric_version(const std::string& text,NumericVersion& out){
    uint32_t fields[3]{};
    size_t cursor=0;
    for(size_t field=0;field<3;++field){
        const size_t start=cursor;
        uint32_t value=0;
        while(cursor<text.size()&&text[cursor]>='0'&&text[cursor]<='9'){
            const uint32_t digit=static_cast<uint32_t>(text[cursor]-'0');
            if(value>(std::numeric_limits<uint32_t>::max()-digit)/10)return false;
            value=value*10+digit;++cursor;
        }
        if(cursor==start||(cursor-start>1&&text[start]=='0'))return false;
        fields[field]=value;
        if(field<2){if(cursor==text.size()||text[cursor]!='.')return false;++cursor;}
    }
    if(cursor!=text.size())return false;
    out={fields[0],fields[1],fields[2]};return true;
}
static bool game_file_version(const std::string& text,std::array<std::uint16_t,4>& out){
    size_t cursor=0;
    for(size_t field=0;field<4;++field){
        const auto start=cursor; uint32_t value=0;
        while(cursor<text.size()&&text[cursor]>='0'&&text[cursor]<='9'){
            value=value*10+static_cast<uint32_t>(text[cursor++]-'0');
            if(value>65535)return false;
        }
        if(cursor==start||(cursor-start>1&&text[start]=='0'))return false;
        out[field]=static_cast<std::uint16_t>(value);
        if(field<3){if(cursor==text.size()||text[cursor++]!='.')return false;}
    }
    return cursor==text.size();
}
static bool hex_hash(const std::string& value){
    return value.size()==64&&std::all_of(value.begin(),value.end(),[](unsigned char c){
        return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');
    });
}
static uint32_t unsigned_field(const Json& value,const char* why){
    require(value.is_number_integer(),why);
    if(!value.is_number_unsigned())require(value.get<int64_t>()>=0,why);
    const auto number=value.get<uint64_t>();
    require(number<=std::numeric_limits<uint32_t>::max(),why);
    return static_cast<uint32_t>(number);
}
std::vector<ScriptSpec> plan_scripts(const fs::path& directory,const std::vector<fs::path>& discovered){
    require(discovered.size()<=4096,"too many ASI modules");
    std::vector<ScriptSpec> specs;for(const auto& p:discovered)specs.push_back({p,{},{},true,{},{},{}});
    // The directory scan is authoritative. Optional metadata is owned by
    // individual modules, never by a central manifest or allowlist.
    (void)directory;
    std::map<std::string,size_t> ids;
    std::vector<std::vector<DependencyVersion>> versions(specs.size());
    for(size_t i=0;i<specs.size();++i){
        const auto file=sidecar_path(specs[i].path);
        try {
        std::error_code ec;
        bool exists=fs::exists(file,ec);require(!ec,"sidecar stat failed");
        if(!exists)continue;
        auto attr=GetFileAttributesW(file.c_str());
        require(attr!=INVALID_FILE_ATTRIBUTES && !(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)),"invalid sidecar path");
        auto size=fs::file_size(file);require(size<=64*1024,"sidecar too large");
        std::ifstream in(file,std::ios::binary);require(bool(in),"sidecar read failed");
        std::string data(static_cast<size_t>(size),'\0');
        require(bool(in.read(data.data(),static_cast<std::streamsize>(size))),"sidecar read failed");
        require(in.peek()==std::char_traits<char>::eof(),"sidecar changed during read");
        std::vector<std::set<std::string>> keys;
        auto callback=[&](int depth,Json::parse_event_t event,Json& parsed){
            require(depth<=32,"sidecar nesting too deep");
            if(event==Json::parse_event_t::object_start)keys.emplace_back();
            else if(event==Json::parse_event_t::object_end)keys.pop_back();
            else if(event==Json::parse_event_t::key)require(keys.back().insert(parsed.get<std::string>()).second,"duplicate sidecar key");
            return true;
        };
        auto e=Json::parse(data,callback);
        require(e.is_object(),"invalid script sidecar");
        for(auto it=e.begin();it!=e.end();++it)require(it.key()=="schema"||it.key()=="id"||it.key()=="version"||it.key()=="enabled"||it.key()=="depends"||it.key()=="game_file_versions"||it.key()=="game_builds","unknown sidecar field");
        for(const auto* field:{"schema","id","version"})
            if(!e.contains(field))throw std::runtime_error(std::string("missing required field '")+field+"'");
        const auto schema=unsigned_field(e.at("schema"),"invalid sidecar schema");
        require(schema==1||schema==2||(schema==3&&e.contains("game_file_versions"))||(schema==4&&e.contains("game_builds")),"invalid sidecar schema");
        require(schema==3||!e.contains("game_file_versions"),"game_file_versions requires schema 3");
        require(schema==4||!e.contains("game_builds"),"game_builds requires schema 4");
        require(!(schema==4&&e.contains("game_file_versions")),"schema 4 uses guest game_builds, not wrapper FileVersion");
        require(e.at("id").is_string(),"field 'id' must be a string");
        require(e.at("version").is_string(),"field 'version' must be a string");
        require(!e.contains("enabled")||e.at("enabled").is_boolean(),"field 'enabled' must be a boolean");
        auto id=e.at("id").get<std::string>();auto version=e.at("version").get<std::string>();
        require(token(id)&&token(version),"invalid module id or version");
        const auto inserted=ids.emplace(id,i);
        if(!inserted.second)throw std::runtime_error("duplicate module id '"+id+"' (already declared by '"
            +diagnostic_label(sidecar_path(specs[inserted.first->second].path))+"')");
        auto& spec=specs[i];spec.id=id;spec.version=version;spec.enabled=e.value("enabled",true);
        NumericVersion parsed{};
        if(schema>=2)require(numeric_version(version,parsed),"invalid numeric module version");
        if(schema==3){
            const auto& allowed=e.at("game_file_versions");
            require(allowed.is_array()&&!allowed.empty()&&allowed.size()<=64,"invalid game_file_versions array");
            std::set<std::array<std::uint16_t,4>> unique_versions;
            for(const auto& item:allowed){
                std::array<std::uint16_t,4> v{};
                require(item.is_string()&&game_file_version(item.get<std::string>(),v)
                    &&unique_versions.insert(v).second,"invalid or duplicate game file version");
                spec.game_file_versions.push_back(v);
            }
        }
        if(schema==4){
            const auto& allowed=e.at("game_builds");
            require(allowed.is_array()&&!allowed.empty()&&allowed.size()<=64,"invalid game_builds array");
            std::set<std::string> unique_builds;
            for(const auto& item:allowed){
                require(item.is_string(),"game_builds entries must be BLAKE3 strings");
                auto hash=item.get<std::string>();
                require(hex_hash(hash),"invalid guest game BLAKE3 build hash");
                std::transform(hash.begin(),hash.end(),hash.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
                require(unique_builds.insert(hash).second,"duplicate guest game build hash");
                spec.game_builds.push_back(std::move(hash));
            }
        }
        std::set<std::string> unique;
        if(e.contains("depends")){
            const auto& dependencies=e.at("depends");
            require(dependencies.is_array(),"invalid dependencies array");
            for(const auto& dependency:dependencies){
                std::string dependency_id;
                if(schema==1){
                    require(dependency.is_string(),"schema 1 dependency must be a string");
                    dependency_id=dependency.get<std::string>();
                }else{
                    require(dependency.is_object(),"schema 2 dependency must be an object");
                    for(auto it=dependency.begin();it!=dependency.end();++it)
                        require(it.key()=="id"||it.key()=="major"||it.key()=="min_minor","unknown dependency field");
                    for(const auto* field:{"id","major","min_minor"})
                        if(!dependency.contains(field))throw std::runtime_error(std::string("dependency missing required field '")+field+"'");
                    require(dependency.at("id").is_string(),"dependency field 'id' must be a string");
                    dependency_id=dependency.at("id").get<std::string>();
                    versions[i].push_back({
                        unsigned_field(dependency.at("major"),"invalid dependency major"),
                        unsigned_field(dependency.at("min_minor"),"invalid dependency min_minor")});
                }
                require(token(dependency_id)&&unique.insert(dependency_id).second,"invalid or duplicate dependency");
                spec.dependencies.push_back(std::move(dependency_id));
            }
        }
        } catch(const Json::parse_error& error) {
            // nlohmann's what() may quote the input, including private fields.
            throw sidecar_error(file,"invalid JSON at byte "+std::to_string(error.byte));
        } catch(const Json::exception& error) {
            throw sidecar_error(file,"invalid JSON value (error "+std::to_string(error.id)+")");
        } catch(const fs::filesystem_error& error) {
            throw sidecar_error(file,"filesystem error "+std::to_string(error.code().value()));
        } catch(const std::exception& error) {
            throw sidecar_error(file,error.what());
        }
    }
    // Resolve every constraint before returning any load plan. Numeric module
    // versions are not service ABI versions; a match does not assert a service exists.
    for(size_t i=0;i<specs.size();++i){
        for(size_t d=0;d<specs[i].dependencies.size();++d){
            const auto& dependency=specs[i].dependencies[d];
            const auto found=ids.find(dependency);
            if(found==ids.end())throw module_error(specs[i],"unknown ASI dependency '"+dependency+"'");
            if(versions[i].empty())continue; // Schema 1 retains ID-only matching.
            NumericVersion supplied{};
            if(!numeric_version(specs[found->second].version,supplied))
                throw module_error(specs[i],"dependency '"+dependency+"' requires numeric provider version; found '"
                    +specs[found->second].version+"'");
            const auto& requested=versions[i][d];
            if(supplied.major!=requested.major||supplied.minor<requested.min_minor)
                throw module_error(specs[i],"dependency version incompatible: '"+dependency+"' requires major "
                    +std::to_string(requested.major)+", minimum minor "+std::to_string(requested.min_minor)
                    +"; found version '"+specs[found->second].version+"'");
        }
    }
    std::vector<ScriptSpec> result;result.reserve(specs.size());std::vector<unsigned char> mark(specs.size());
    auto visit=[&](auto&& self,size_t i,size_t depth)->void{
        if(depth>256)throw module_error(specs[i],"dependency depth limit (256)");
        if(mark[i]==1)throw module_error(specs[i],"cyclic ASI dependency involving '"+specs[i].id+"'");
        if(mark[i]==2)return;
        mark[i]=1;
        for(const auto& dep:specs[i].dependencies){auto found=ids.find(dep);
            if(found==ids.end())throw module_error(specs[i],"unknown ASI dependency '"+dep+"'");
            self(self,found->second,depth+1);}
        mark[i]=2;result.push_back(specs[i]);
    };
    for(size_t i=0;i<specs.size();++i)visit(visit,i,0);
    return result;
}
}
