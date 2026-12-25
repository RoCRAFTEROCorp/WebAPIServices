#include "network/asset_client.hpp"
#include "network/auth.hpp"
#include <curl/curl.h>
#include <fstream>
#include <sstream>
#include <vector>
#include <limits>
#include <filesystem>
#include <cstdlib>

namespace altoria {
namespace {
constexpr size_t kResponseLimit=2*1024*1024;
struct Buffer { std::string data; bool overflow=false; };
size_t write_cb(char* p,size_t s,size_t n,void* u){auto*b=static_cast<Buffer*>(u);if(s&&n>(std::numeric_limits<size_t>::max)()/s)return 0;size_t z=s*n;if(z>kResponseLimit-b->data.size()){b->overflow=true;return 0;}b->data.append(p,z);return z;}
size_t file_cb(char*p,size_t s,size_t n,void*u){auto*f=static_cast<std::ofstream*>(u);size_t z=s*n;f->write(p,static_cast<std::streamsize>(z));return *f?z:0;}
bool init(){static bool ok=curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;return ok;}
std::string base_url(std::string b){while(!b.empty()&&b.back()=='/')b.pop_back();return b;}
std::string b64(const std::string& in){static const char*t="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";std::string o;for(size_t i=0;i<in.size();i+=3){unsigned a=(unsigned char)in[i],b=i+1<in.size()?(unsigned char)in[i+1]:0,c=i+2<in.size()?(unsigned char)in[i+2]:0;o+=t[a>>2];o+=t[((a&3)<<4)|(b>>4)];o+=i+1<in.size()?t[((b&15)<<2)|(c>>6)]:'=';o+=i+2<in.size()?t[c&63]:'=';}return o;}
std::string json_escape(const std::string&s){std::string o;for(unsigned char c:s){switch(c){case '"':o+="\\\"";break;case '\\':o+="\\\\";break;case '\n':o+="\\n";break;case '\r':o+="\\r";break;case '\t':o+="\\t";break;default:if(c<32){static const char*h="0123456789abcdef";o+="\\u00";o+=h[c>>4];o+=h[c&15];}else o+=char(c);}}return o;}
AssetAPIResult request(const std::string& url,const std::string& token,const std::string& method,const std::string& body,const std::string& output=""){
 AssetAPIResult r;std::string security_error;if(!secure_api_base(url,security_error)){r.body=security_error;return r;}if(!init()){r.body="libcurl initialization failed";return r;}CURL*c=curl_easy_init();if(!c){r.body="could not create HTTP request";return r;}curl_slist*h=nullptr;std::string auth="Authorization: Bearer "+token;h=curl_slist_append(h,auth.c_str());h=curl_slist_append(h,"Accept: application/json");if(!body.empty()){h=curl_slist_append(h,"Content-Type: application/json");}
 Buffer b;std::ofstream file;if(!output.empty()){file.open(output,std::ios::binary|std::ios::trunc);if(!file){r.body="cannot open output file";curl_slist_free_all(h);curl_easy_cleanup(c);return r;}}
 curl_easy_setopt(c,CURLOPT_URL,url.c_str());curl_easy_setopt(c,CURLOPT_HTTPHEADER,h);curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,10L);curl_easy_setopt(c,CURLOPT_TIMEOUT,180L);curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);curl_easy_setopt(c,CURLOPT_USERAGENT,"AltoriaPlay-Studio/1.0");
 if(method=="POST"){curl_easy_setopt(c,CURLOPT_POST,1L);curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.data());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE_LARGE,(curl_off_t)body.size());}
 else if(method=="GET"){curl_easy_setopt(c,CURLOPT_HTTPGET,1L);}else if(method=="PUT"){curl_easy_setopt(c,CURLOPT_CUSTOMREQUEST,"PUT");curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.data());curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE_LARGE,(curl_off_t)body.size());}
 if(output.empty()){curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,write_cb);curl_easy_setopt(c,CURLOPT_WRITEDATA,&b);}else{curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,file_cb);curl_easy_setopt(c,CURLOPT_WRITEDATA,&file);}
 CURLcode code=curl_easy_perform(c);if(code==CURLE_OK){long status=0;curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);r.http_status=(int)status;r.ok=status>=200&&status<300;r.body=output.empty()?std::move(b.data):(r.ok?"download saved to "+output:"download failed; HTTP "+std::to_string(status));}else r.body=b.overflow?"API response exceeded 2 MiB":curl_easy_strerror(code);
 if(file.is_open()) file.close();
 curl_slist_free_all(h);
 curl_easy_cleanup(c);
 return r;
}
}
AssetAPIResult set_game_assets(const std::string&b,const std::string&t,long long gid,const std::string&csv){
 if(gid<=0) return {false,0,"invalid game id"};
 std::stringstream ss(csv);
 std::string item;
 std::string body="{\"assets\":[";
 bool first=true;
 while(std::getline(ss,item,',')){if(item.empty())continue;char*end=nullptr;long long id=std::strtoll(item.c_str(),&end,10);if(!end||*end||id<=0)return {false,0,"asset IDs must be positive comma-separated integers"};if(!first)body+=",";first=false;body+="{\"asset_id\":"+std::to_string(id)+",\"required\":true}";}
 body+="]}";return request(base_url(b)+"/altoriaplay-service/games/"+std::to_string(gid)+"/assets",t,"PUT",body);
}
AssetAPIResult list_assets(const std::string& b,const std::string&t){return request(base_url(b)+"/altoriaplay-service/assets",t,"GET","");}
AssetAPIResult list_catalog(const std::string& b,const std::string&t){return request(base_url(b)+"/altoriaplay-service/catalog",t,"GET","");}
AssetAPIResult publish_catalog_item(const std::string&b,const std::string&t,long long id){if(id<=0)return {false,0,"invalid catalog item id"};return request(base_url(b)+"/altoriaplay-service/catalog/"+std::to_string(id)+"/publish",t,"POST","{}");}
AssetAPIResult upload_catalog_asset(const std::string&b,const std::string&t,const std::string&name,const std::string&description,long long price,const std::string&type,const std::string&path){
 if(price<0) return {false,0,"price must be non-negative"};
 std::ifstream f(path,std::ios::binary);
 if(!f) return {false,0,"cannot open catalog asset file"};
 std::ostringstream ss;
 ss<<f.rdbuf();
 std::string raw=ss.str();
 if(raw.empty()||raw.size()>50ULL*1024*1024)
  return {false,0,"catalog asset must be between 1 byte and 50 MiB"};
 std::string body="{\"name\":\""+json_escape(name)+"\",\"description\":\""+json_escape(description)+"\",\"price_bricks\":"+std::to_string(price)+",\"asset_type\":\""+json_escape(type)+"\",\"asset_data_b64\":\""+b64(raw)+"\"}";
 return request(base_url(b)+"/altoriaplay-service/catalog",t,"POST",body);
}
AssetAPIResult download_catalog_asset(const std::string&b,const std::string&t,long long id,const std::string&p){if(id<=0)return {false,0,"invalid catalog item id"};return request(base_url(b)+"/altoriaplay-service/catalog/"+std::to_string(id)+"/asset",t,"GET","",p);}
AssetAPIResult download_game_asset(const std::string&b,const std::string&t,long long gid,long long aid,const std::string&p){if(gid<=0||aid<=0)return {false,0,"invalid game or asset id"};return request(base_url(b)+"/altoriaplay-service/games/"+std::to_string(gid)+"/assets/"+std::to_string(aid)+"/download",t,"GET","",p);}

AssetAPIResult download_asset(const std::string&b,const std::string&t,long long id,const std::string&p){if(id<=0)return {false,0,"invalid asset id"};return request(base_url(b)+"/altoriaplay-service/assets/"+std::to_string(id)+"/download",t,"GET","",p);}
AssetAPIResult upload_asset(const std::string&b,const std::string&t,const std::string&name,const std::string&type,const std::string&format,const std::string&path,const std::string&visibility){
 std::ifstream f(path,std::ios::binary);if(!f)return {false,0,"cannot open asset file"};std::ostringstream ss;ss<<f.rdbuf();std::string raw=ss.str();if(raw.empty()||raw.size()>50ULL*1024*1024)return {false,0,"asset must be between 1 byte and 50 MiB"};std::string body="{\"name\":\""+json_escape(name)+"\",\"asset_type\":\""+json_escape(type)+"\",\"format\":\""+json_escape(format)+"\",\"visibility\":\""+json_escape(visibility)+"\",\"data_b64\":\""+b64(raw)+"\"}";return request(base_url(b)+"/altoriaplay-service/assets",t,"POST",body);
}
}
