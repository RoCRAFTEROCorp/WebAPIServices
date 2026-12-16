#pragma once
#include <string>
namespace altoria {
struct AuthResult { bool ok=false; int http_status=0; std::string body, token; };
AuthResult studio_login(const std::string&,const std::string&,const std::string&);
AuthResult studio_register(const std::string&,const std::string&,const std::string&,const std::string&);
AuthResult studio_me(const std::string&,const std::string&);
AuthResult studio_logout(const std::string&,const std::string&);
AuthResult studio_set_presence(const std::string&,const std::string&,int);
bool save_studio_token(const std::string&,std::string&);
std::string load_studio_token();
bool clear_studio_token(std::string&);
bool save_player_token(const std::string&, std::string&);
std::string load_player_token();
bool clear_player_token(std::string&);
bool secure_api_base(const std::string&,std::string&);
}
