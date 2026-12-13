#include "network/auth.hpp"
#include <curl/curl.h>
#include <cstdlib>
#include <cstdio>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <wincred.h>
#endif
namespace altoria { namespace {
struct B{std::string s;}; size_t wr(char*p,size_t a,size_t b,void*u){auto*x=(B*)u;size_t n=a*b;if(n>1048576-x->s.size())return 0;x->s.append(p,n);return n;}
std::string trim(std::string s){while(!s.empty()&&s.back()=='/')s.pop_back();return s;}
std::string esc(const std::string&s){std::string o;for(char c:s){if(c=='"'||c=='\\')o+='\\';if((unsigned char)c>=32)o+=c;}return o;}
AuthResult call(const std::string&base,const std::string&path,const std::string&body,const std::string&token,const char* method){
 AuthResult r;std::string e;if(!secure_api_base(base,e)){r.body=e;return r;}static bool init=curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;if(!init){r.body="libcurl initialization failed";return r;}CURL*c=curl_easy_init();if(!c){r.body="request initialization failed";return r;}B b;curl_slist*h=nullptr;h=curl_slist_append(h,"Accept: application/json");if(method && std::string(method)!="GET")h=curl_slist_append(h,"Content-Type: application/json");if(!token.empty()){auto a="Authorization: Bearer "+token;h=curl_slist_append(h,a.c_str());}auto url=trim(base)+path;curl_easy_setopt(c,CURLOPT_URL,url.c_str());curl_easy_setopt(c,CURLOPT_HTTPHEADER,h);curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,wr);curl_easy_setopt(c,CURLOPT_WRITEDATA,&b);curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,10L);curl_easy_setopt(c,CURLOPT_TIMEOUT,30L);curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);if(method && std::string(method)!="GET"){curl_easy_setopt(c,CURLOPT_CUSTOMREQUEST,method);curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.c_str());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE,(long)body.size());}else curl_easy_setopt(c,CURLOPT_HTTPGET,1L);auto rc=curl_easy_perform(c);long st=0;if(rc==CURLE_OK)curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&st);r.http_status=(int)st;r.ok=rc==CURLE_OK&&st>=200&&st<300;r.body=rc==CURLE_OK?b.s:curl_easy_strerror(rc);auto q=b.s.find("\"token\"");if(q!=std::string::npos&&(q=b.s.find(':',q))!=std::string::npos&&(q=b.s.find('"',q))!=std::string::npos){auto z=b.s.find('"',q+1);if(z!=std::string::npos)r.token=b.s.substr(q+1,z-q-1);}curl_slist_free_all(h);curl_easy_cleanup(c);return r;
}}
bool secure_api_base(const std::string&b,std::string&e){if(b.rfind("https://",0)==0||b.rfind("http://localhost",0)==0||b.rfind("http://127.0.0.1",0)==0||b.rfind("http://[::1]",0)==0)return true;e="HTTPS is required except for localhost development servers";return false;}
AuthResult studio_login(const std::string&b,const std::string&u,const std::string&p){return call(b,"/altoriaplay-service/auth/login","{\"username\":\""+esc(u)+"\",\"password\":\""+esc(p)+"\"}","","POST");}
AuthResult studio_register(const std::string&b,const std::string&u,const std::string&m,const std::string&p){return call(b,"/altoriaplay-service/auth/register","{\"username\":\""+esc(u)+"\",\"email\":\""+esc(m)+"\",\"password\":\""+esc(p)+"\"}","","POST");}
AuthResult studio_me(const std::string&b,const std::string&t){return call(b,"/altoriaplay-service/auth/me","",t,"GET");}
AuthResult studio_logout(const std::string&b,const std::string&t){return call(b,"/altoriaplay-service/auth/logout","{}",t,"POST");}
AuthResult studio_set_presence(const std::string&b,const std::string&t,int status){return call(b,"/altoriaplay-service/presence","{\"status\":"+std::to_string(status)+"}",t,"PUT");}
bool save_studio_token(const std::string&t,std::string&e){if(t.empty()){e="empty token";return false;}
#ifdef _WIN32
 CREDENTIALA c{};c.Type=CRED_TYPE_GENERIC;c.TargetName=(LPSTR)"AltoriaPlay.Studio.Session";c.CredentialBlob=(LPBYTE)t.data();c.CredentialBlobSize=(DWORD)t.size();c.Persist=CRED_PERSIST_LOCAL_MACHINE;c.UserName=(LPSTR)"AltoriaPlay";if(!CredWriteA(&c,0)){e="Credential Manager write failed";return false;}return true;
#elif defined(__APPLE__)
 std::string cmd="security add-generic-password -U -a AltoriaPlay -s AltoriaPlay.Studio.Session -w '"+t+"' >/dev/null 2>&1";if(system(cmd.c_str())){e="Keychain write failed";return false;}return true;
#else
 std::string cmd="printf '%s' '"+t+"' | secret-tool store --label='AltoriaPlay Studio' application AltoriaPlay attribute session >/dev/null 2>&1";if(system(cmd.c_str())){e="Secret Service unavailable; install secret-tool";return false;}return true;
#endif
}
std::string load_studio_token(){
#ifdef _WIN32
 PCREDENTIALA c=nullptr;if(!CredReadA("AltoriaPlay.Studio.Session",CRED_TYPE_GENERIC,0,&c))return {};std::string s((char*)c->CredentialBlob,c->CredentialBlobSize);CredFree(c);return s;
#elif defined(__APPLE__)
 FILE*f=popen("security find-generic-password -a AltoriaPlay -s AltoriaPlay.Studio.Session -w 2>/dev/null","r");
#else
 FILE*f=popen("secret-tool lookup application AltoriaPlay attribute session 2>/dev/null","r");
#endif
 if(!f)return {};char b[8192];std::string s;while(fgets(b,sizeof b,f))s+=b;pclose(f);while(!s.empty()&&(s.back()=='\n'||s.back()=='\r'))s.pop_back();return s;}
bool clear_studio_token(std::string&e){
#ifdef _WIN32
 if(!CredDeleteA("AltoriaPlay.Studio.Session",CRED_TYPE_GENERIC,0)&&GetLastError()!=ERROR_NOT_FOUND){e="Credential Manager delete failed";return false;}return true;
#elif defined(__APPLE__)
 if(system("security delete-generic-password -a AltoriaPlay -s AltoriaPlay.Studio.Session >/dev/null 2>&1")){e="Keychain delete failed";return false;}return true;
#else
 if(system("secret-tool clear application AltoriaPlay attribute session >/dev/null 2>&1")){e="Secret Service delete failed";return false;}return true;
#endif
}
}
