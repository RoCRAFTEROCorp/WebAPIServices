#include "network/auth.hpp"
#include <curl/curl.h>
#include <cstdlib>
#include <cstdio>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#endif
namespace altoria { namespace {
struct B{std::string s;}; size_t wr(char*p,size_t a,size_t b,void*u){auto*x=(B*)u;size_t n=a*b;if(n>1048576-x->s.size())return 0;x->s.append(p,n);return n;}
std::string trim(std::string s){while(!s.empty()&&s.back()=='/')s.pop_back();return s;}
// Encode arbitrary UTF-8 input as a valid JSON string. Credentials may contain
// quotes, backslashes, tabs, or other control characters; dropping those bytes
// changes the password and can make a correct login appear to be rejected.
std::string json_quote(const std::string& value) {
 static constexpr char hex[] = "0123456789abcdef";
 std::string out;
 out.reserve(value.size() + 2);
 out.push_back('"');
 for (unsigned char ch : value) {
  switch (ch) {
   case '"': out += "\\\""; break;
   case '\\': out += "\\\\"; break;
   case '\b': out += "\\b"; break;
   case '\f': out += "\\f"; break;
   case '\n': out += "\\n"; break;
   case '\r': out += "\\r"; break;
   case '\t': out += "\\t"; break;
   default:
    if (ch < 0x20) {
     out += "\\u00";
     out.push_back(hex[(ch >> 4) & 0x0f]);
     out.push_back(hex[ch & 0x0f]);
    } else {
     out.push_back(static_cast<char>(ch));
    }
  }
 }
 out.push_back('"');
 return out;
}
std::string extract_json_string(const std::string& json, const std::string& key) {
 const std::string marker = "\"" + key + "\"";
 size_t pos = json.find(marker);
 if (pos == std::string::npos) return {};
 pos = json.find(':', pos + marker.size());
 if (pos == std::string::npos) return {};
 ++pos;
 while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
 if (pos >= json.size() || json[pos++] != '\"') return {};
 std::string value;
 bool escaped = false;
 for (; pos < json.size(); ++pos) {
  const char ch = json[pos];
  if (escaped) {
   switch (ch) {
    case '\"': value.push_back('\"'); break;
    case '\\': value.push_back('\\'); break;
    case '/': value.push_back('/'); break;
    case 'b': value.push_back('\b'); break;
    case 'f': value.push_back('\f'); break;
    case 'n': value.push_back('\n'); break;
    case 'r': value.push_back('\r'); break;
    case 't': value.push_back('\t'); break;
    default: return {}; // Session tokens should not need Unicode escapes.
   }
   escaped = false;
  } else if (ch == '\\') {
   escaped = true;
  } else if (ch == '\"') {
   return value;
  } else {
   value.push_back(ch);
  }
 }
 return {};
}
#ifndef _WIN32
std::string shell_quote(const std::string& value){
 std::string quoted="'";
 for(char ch:value){if(ch=='\'')quoted+="'\\''";else quoted+=ch;}
 quoted+='\'';
 return quoted;
}
#endif
AuthResult call(const std::string&base,const std::string&path,const std::string&body,const std::string&token,const char* method){
 AuthResult r;std::string e;if(!secure_api_base(base,e)){r.body=e;return r;}static bool init=curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;if(!init){r.body="libcurl initialization failed";return r;}CURL*c=curl_easy_init();if(!c){r.body="request initialization failed";return r;}B b;curl_slist*h=nullptr;h=curl_slist_append(h,"Accept: application/json");if(method && std::string(method)!="GET")h=curl_slist_append(h,"Content-Type: application/json");if(!token.empty()){auto a="Authorization: Bearer "+token;h=curl_slist_append(h,a.c_str());}auto url=trim(base)+path;curl_easy_setopt(c,CURLOPT_URL,url.c_str());curl_easy_setopt(c,CURLOPT_HTTPHEADER,h);curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,wr);curl_easy_setopt(c,CURLOPT_WRITEDATA,&b);curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,10L);curl_easy_setopt(c,CURLOPT_TIMEOUT,30L);curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);if(method && std::string(method)!="GET"){curl_easy_setopt(c,CURLOPT_CUSTOMREQUEST,method);curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.c_str());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE,(long)body.size());}else curl_easy_setopt(c,CURLOPT_HTTPGET,1L);auto rc=curl_easy_perform(c);long st=0;if(rc==CURLE_OK)curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&st);r.http_status=(int)st;r.ok=rc==CURLE_OK&&st>=200&&st<300;r.body=rc==CURLE_OK?b.s:curl_easy_strerror(rc);r.token=extract_json_string(b.s,"token");curl_slist_free_all(h);curl_easy_cleanup(c);return r;
}}
namespace {
bool valid_url_authority(const std::string& url, size_t scheme_length,
                         std::string& host, bool& has_port) {
 if(url.size()<=scheme_length)return false;
 const size_t authority_end=url.find_first_of("/?#",scheme_length);
 const std::string authority=url.substr(scheme_length,authority_end==std::string::npos
                                      ?std::string::npos:authority_end-scheme_length);
 if(authority.empty()||authority.find('@')!=std::string::npos||
    authority.find('\\')!=std::string::npos)return false;
 for(unsigned char ch:authority)if(ch<=0x20||ch==0x7f)return false;
 std::string port;
 if(authority.front()=='['){
  const size_t close=authority.find(']');
  if(close==std::string::npos)return false;
  host=authority.substr(0,close+1);
  const std::string suffix=authority.substr(close+1);
  if(!suffix.empty()){
   if(suffix.front()!=':')return false;
   port=suffix.substr(1);
  }
 }else{
  const size_t colon=authority.find(':');
  host=authority.substr(0,colon);
  if(colon!=std::string::npos){
   if(authority.find(':',colon+1)!=std::string::npos)return false;
   port=authority.substr(colon+1);
  }
 }
 if(host.empty())return false;
 has_port=!port.empty();
 if((!port.empty()||(!authority.empty()&&authority.back()==':'))){
  if(port.empty()||port.size()>5)return false;
  unsigned value=0;
  for(char digit:port){if(digit<'0'||digit>'9')return false;value=value*10u+unsigned(digit-'0');}
  if(value==0||value>65535)return false;
 }
 return true;
}
}
bool secure_api_base(const std::string& b,std::string& e){
 std::string host;bool has_port=false;
 if(b.rfind("https://",0)==0&&valid_url_authority(b,8,host,has_port))return true;
 if(b.rfind("http://",0)==0&&valid_url_authority(b,7,host,has_port)&&
    (host=="localhost"||host=="127.0.0.1"||host=="[::1]"))return true;
 e="A valid HTTPS URL is required; HTTP is allowed only for localhost development servers";
 return false;
}
AuthResult studio_login(const std::string& b, const std::string& identity,
                        const std::string& password) {
 // Do not put an email address into `username` as well as `email`. Several
 // compatible API deployments choose the first non-empty field and then
 // perform a username-only lookup. Sending both with the same value makes an
 // email login fail on those deployments even though the same credentials
 // work in clients that send only `email`.
 //
 // The bundled Go API accepts either field: it falls back to `email` whenever
 // `username` is empty, and then matches that identity against username/email.
 // Usernames are restricted to an alphabet that cannot contain '@', so this
 // is an unambiguous and backward-compatible discriminator.
 const bool isEmail = identity.find('@') != std::string::npos;
 const std::string identityField = isEmail
     ? "\"email\":" + json_quote(identity)
     : "\"username\":" + json_quote(identity);
 const std::string body = "{" + identityField +
                          ",\"password\":" + json_quote(password) + "}";
 return call(b, "/altoriaplay-service/auth/login", body, "", "POST");
}
AuthResult studio_register(const std::string&b,const std::string&u,const std::string&m,const std::string&p){
 const std::string body = "{\"username\":" + json_quote(u) +
                          ",\"email\":" + json_quote(m) +
                          ",\"password\":" + json_quote(p) + "}";
 return call(b,"/altoriaplay-service/auth/register",body,"","POST");
}
AuthResult studio_me(const std::string&b,const std::string&t){return call(b,"/altoriaplay-service/auth/me","",t,"GET");}
AuthResult studio_logout(const std::string&b,const std::string&t){return call(b,"/altoriaplay-service/auth/logout","{}",t,"POST");}
AuthResult studio_set_presence(const std::string&b,const std::string&t,int status){return call(b,"/altoriaplay-service/presence","{\"status\":"+std::to_string(status)+"}",t,"PUT");}
bool save_studio_token(const std::string&t,std::string&e){if(t.empty()){e="empty token";return false;}
#ifdef _WIN32
 CREDENTIALA c{};c.Type=CRED_TYPE_GENERIC;c.TargetName=(LPSTR)"AltoriaPlay.Studio.Session";c.CredentialBlob=(LPBYTE)t.data();c.CredentialBlobSize=(DWORD)t.size();c.Persist=CRED_PERSIST_LOCAL_MACHINE;c.UserName=(LPSTR)"AltoriaPlay";if(!CredWriteA(&c,0)){e="Credential Manager write failed";return false;}return true;
#elif defined(__APPLE__)
 std::string cmd="security add-generic-password -U -a AltoriaPlay -s AltoriaPlay.Studio.Session -w "+shell_quote(t)+" >/dev/null 2>&1";if(system(cmd.c_str())){e="Keychain write failed";return false;}return true;
#else
 std::string cmd="printf '%s' "+shell_quote(t)+" | secret-tool store --label='AltoriaPlay Studio' application AltoriaPlay attribute session >/dev/null 2>&1";if(system(cmd.c_str())){e="Secret Service unavailable; install secret-tool";return false;}return true;
#endif
}
std::string load_studio_token(){
#ifdef _WIN32
 PCREDENTIALA credential=nullptr;
 if(!CredReadA("AltoriaPlay.Studio.Session",CRED_TYPE_GENERIC,0,&credential))return {};
 std::string token(reinterpret_cast<const char*>(credential->CredentialBlob),
                   static_cast<size_t>(credential->CredentialBlobSize));
 CredFree(credential);
 return token;
#else
 FILE* file=nullptr;
 #ifdef __APPLE__
 file=popen("security find-generic-password -a AltoriaPlay -s AltoriaPlay.Studio.Session -w 2>/dev/null","r");
 #else
 file=popen("secret-tool lookup application AltoriaPlay attribute session 2>/dev/null","r");
 #endif
 if(!file)return {};
 char buffer[8192];
 std::string token;
 while(fgets(buffer,sizeof buffer,file))token+=buffer;
 pclose(file);
 while(!token.empty()&&(token.back()=='\n'||token.back()=='\r'))token.pop_back();
 return token;
#endif
}
bool clear_studio_token(std::string&e){
#ifdef _WIN32
 if(!CredDeleteA("AltoriaPlay.Studio.Session",CRED_TYPE_GENERIC,0)&&GetLastError()!=ERROR_NOT_FOUND){e="Credential Manager delete failed";return false;}return true;
#elif defined(__APPLE__)
 if(system("security delete-generic-password -a AltoriaPlay -s AltoriaPlay.Studio.Session >/dev/null 2>&1")){e="Keychain delete failed";return false;}return true;
#else
 if(system("secret-tool clear application AltoriaPlay attribute session >/dev/null 2>&1")){e="Secret Service delete failed";return false;}return true;
#endif
}

// Player credentials use a separate keyring entry so logging in to Player does
// not replace the independently managed Studio session.
bool save_player_token(const std::string& token, std::string& error) {
 if (token.empty()) { error = "empty token"; return false; }
#ifdef _WIN32
 CREDENTIALA credential{}; credential.Type=CRED_TYPE_GENERIC;
 credential.TargetName=(LPSTR)"AltoriaPlay.Player.Session";
 credential.CredentialBlob=(LPBYTE)token.data();
 credential.CredentialBlobSize=(DWORD)token.size(); credential.Persist=CRED_PERSIST_LOCAL_MACHINE;
 credential.UserName=(LPSTR)"AltoriaPlay";
 if(!CredWriteA(&credential,0)){error="Credential Manager write failed";return false;} return true;
#elif defined(__APPLE__)
 std::string command="security add-generic-password -U -a AltoriaPlay -s AltoriaPlay.Player.Session -w "+shell_quote(token)+" >/dev/null 2>&1";
 if(system(command.c_str())){error="Keychain write failed";return false;} return true;
#else
 std::string command="printf '%s' "+shell_quote(token)+" | secret-tool store --label='AltoriaPlay Player' application AltoriaPlay attribute player_session >/dev/null 2>&1";
 if(system(command.c_str())){error="Secret Service unavailable; install secret-tool";return false;} return true;
#endif
}
std::string load_player_token() {
#ifdef _WIN32
 PCREDENTIALA credential=nullptr;
 if(!CredReadA("AltoriaPlay.Player.Session",CRED_TYPE_GENERIC,0,&credential))return {};
 std::string token(reinterpret_cast<const char*>(credential->CredentialBlob), static_cast<size_t>(credential->CredentialBlobSize));
 CredFree(credential); return token;
#else
 FILE* file=nullptr;
 #ifdef __APPLE__
 file=popen("security find-generic-password -a AltoriaPlay -s AltoriaPlay.Player.Session -w 2>/dev/null","r");
 #else
 file=popen("secret-tool lookup application AltoriaPlay attribute player_session 2>/dev/null","r");
 #endif
 if(!file)return {};
 char buffer[8192]; std::string token; while(fgets(buffer,sizeof buffer,file))token+=buffer; pclose(file);
 while(!token.empty()&&(token.back()=='\n'||token.back()=='\r'))token.pop_back(); return token;
#endif
}
bool clear_player_token(std::string& error) {
#ifdef _WIN32
 if(!CredDeleteA("AltoriaPlay.Player.Session",CRED_TYPE_GENERIC,0)&&GetLastError()!=ERROR_NOT_FOUND){error="Credential Manager delete failed";return false;} return true;
#elif defined(__APPLE__)
 if(system("security delete-generic-password -a AltoriaPlay -s AltoriaPlay.Player.Session >/dev/null 2>&1")){error="Keychain delete failed";return false;} return true;
#else
 if(system("secret-tool clear application AltoriaPlay attribute player_session >/dev/null 2>&1")){error="Secret Service delete failed";return false;} return true;
#endif
}
}
