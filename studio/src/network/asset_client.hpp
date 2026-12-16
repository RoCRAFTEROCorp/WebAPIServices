#pragma once
#include <string>
namespace altoria {
struct AssetAPIResult { bool ok=false; int http_status=0; std::string body; };
AssetAPIResult list_catalog(const std::string& api_base,const std::string& token);
AssetAPIResult publish_catalog_item(const std::string& api_base,const std::string& token,long long item_id);
AssetAPIResult upload_catalog_asset(const std::string& api_base,const std::string& token,const std::string& name,const std::string& description,long long price_bricks,const std::string& asset_type,const std::string& file_path);
AssetAPIResult download_catalog_asset(const std::string& api_base,const std::string& token,long long item_id,const std::string& output_path);
AssetAPIResult download_game_asset(const std::string& api_base,const std::string& token,long long game_id,long long asset_id,const std::string& output_path);
AssetAPIResult set_game_assets(const std::string& api_base,const std::string& token,long long game_id,const std::string& asset_ids_csv);
AssetAPIResult list_assets(const std::string& api_base,const std::string& token);
AssetAPIResult download_asset(const std::string& api_base,const std::string& token,long long asset_id,const std::string& output_path);
AssetAPIResult upload_asset(const std::string& api_base,const std::string& token,const std::string& name,const std::string& asset_type,const std::string& format,const std::string& file_path,const std::string& visibility="private");
}
