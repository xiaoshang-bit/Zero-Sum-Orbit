#pragma once
#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
namespace moonflight {
inline bool ascii_filename(const std::string& value){return !value.empty()&&std::all_of(value.begin(),value.end(),[](unsigned char c){return c>=32&&c<127;});}
// Display names remain in JSON. Only filesystem basenames use this ASCII form.
inline std::string storage_basename(const std::string& display,const std::string& fallback="ship"){
    std::string out;uint64_t hash=14695981039346656037ull;
    bool changed=false;
    for(unsigned char c:display){hash=(hash^c)*1099511628211ull;const bool letter=(c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9');if(letter||c=='_'||c=='-')out.push_back(char(c));else{changed=true;if(c==' '&&!out.empty()&&out.back()!='_')out.push_back('_');}}
    while(!out.empty()&&(out.back()=='_'||out.back()=='-')){out.pop_back();changed=true;}
    std::string safe_fallback;for(unsigned char c:fallback)if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9'))safe_fallback.push_back(char(c));
    if(safe_fallback.empty())safe_fallback="ship";if(safe_fallback.size()>24)safe_fallback.resize(24);
    if(out.empty()){out=safe_fallback;changed=true;}
    std::string upper=out;for(char& c:upper)if(c>='a'&&c<='z')c=char(c-'a'+'A');
    const bool reserved=upper=="CON"||upper=="PRN"||upper=="AUX"||upper=="NUL"||(upper.size()==4&&(upper.substr(0,3)=="COM"||upper.substr(0,3)=="LPT")&&upper[3]>='1'&&upper[3]<='9');
    if(reserved){out=safe_fallback+"_"+out;changed=true;}
    // Export dialogs submit the generated prefix and hash a second time.
    if(out.size()>64||(changed&&out.size()>48)){out.resize(48);changed=true;}
    if(changed){std::ostringstream tail;tail<<'_'<<std::hex<<std::setw(12)<<std::setfill('0')<<(hash&0xffffffffffffull);out+=tail.str();}
    return out;
}
}
