#include "Settings.h"
#include <fstream>
#include <iostream>
#include <streambuf>

using namespace imba;
using json = nlohmann::json;

static const std::map<int, std::string> kUsersMapping {
   { static_cast<int>(Users::Notify), "notif" },
   { static_cast<int>(Users::UI), "UI" },
   { static_cast<int>(Users::Armory), "armory" },
   { static_cast<int>(Users::Bitcoin), "bitcoin" },
};

std::string User::name() const
{
   const auto itUser = kUsersMapping.find(value());
   return (itUser == kUsersMapping.end())
      ? convo::msg::User::name() : itUser->second;
}

std::shared_ptr<imba::User> imba::User::create(const std::string& name)
{
   for (const auto& [val, nm] : kUsersMapping) {
      if (nm == name) {
         return std::make_shared<imba::User>(static_cast<imba::Users>(val));
      }
   }
   return nullptr;
}


bool Settings::loadFromFile(const std::string& settingsFile)
{
   std::ifstream f(settingsFile);
   if (!f.is_open()) {
      if (logger_) {
         logger_->error("failed to open {}", settingsFile);
      }
      return false;
   }
   std::string buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
   if (f.fail()) {
      if (logger_) {
         logger_->error("failed to read {}", settingsFile);
      }
      return false;
   }
   if (logger_) {
      logger_->info("parsing {}", settingsFile);
   }
   for (const auto& c : buf) {
      if (isspace(c)) {
         continue;
      }
      if (c != '{') {
         buf = "{" + buf + "}";
      }
      break;
   }
   return loadFromBuf(buf);
}

bool Settings::loadFromBuf(const std::string& buf)
{
   try {
      const auto obj = json::parse(buf);
      if (obj.contains("log_file")) {
         logFile_ = obj["log_file"].get<std::string>();
      }
      if (obj.contains("log_level")) {
         logLevel_ = obj["log_level"].get<unsigned>();
      }
      else {
         logLevel_ = 1; //debug
      }

      if (obj.contains("dump_API") && obj["dump_API"].is_boolean()) {
         dumpAPI_ = obj["dump_API"].get<bool>();
      }
      else {
         dumpAPI_ = false;
      }

      if (obj.contains("UI") && obj["UI"].is_object()) {
         ui_ = obj["UI"];
      }
      else {
         ui_ = json::object();
      }

      if (obj.contains("armory") && obj["armory"].is_object()) {
         armory_ = obj["armory"];
      }
      if (obj.contains("bitcoin") && obj["bitcoin"].is_object()) {
         bitcoin_ = obj["bitcoin"];
      }
      if (obj.contains("notify") && obj["notify"].is_object()) {
         notify_ = obj["notify"];
      }

      if (logger_) {
         logger_->info("log_file:{}, log_level:{}, dump_API:{}, UI: {}, armory: {}"
            ", bitcoin: {}, notify: {}", logFile_, logLevel_, dumpAPI_, dump(ui_)
            , dump(armory_), dump(bitcoin_), dump(notify_));
      }
   }
   catch (const json::exception& e) {
      if (logger_) {
         logger_->error("failed to parse {}: {}", buf, e.what());
      }
      return false;
   }
   return true;
}

static void replacePassword(json& obj)
{
   for (auto& [key, item] : obj.items()) {
      if ((key == "password") && item.is_string() && !item.get<std::string>()
         .empty()) {
         item = "*****";
      }
      else if (item.is_object()) {
         replacePassword(item);
      }
      else if (item.is_array()) for (auto& it : item) {
         if (it.is_object()) {
            replacePassword(it);
         }
      }
   }
}

std::string Settings::dump(const json& obj)
{
   if (obj.is_null()) { return "nil"; }
   auto objCopy = obj;
   replacePassword(objCopy);
   return objCopy.dump();
}
