#ifndef __IMBA_SETTINGS_H__
#define __IMBA_SETTINGS_H__

#include <chrono>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include "MessageBus/Envelope.h"

#define DECLARE_SETTING(T, N) \
public:\
   T N() const { return N##_; }\
protected:\
   T N##_{};

namespace imba {

      enum class Users : convo::msg::UserValue
      {
         Unknown = 0,
         UI,
         Notify,
         Armory,
         Bitcoin = 100, //allow for multiple bitcoin core instances (only 1 supported, yet)
         Liquid = 200,  //currently unsupported
      };

      class User : public convo::msg::User
      {
      public:
         User(Users value) : convo::msg::User(static_cast<convo::msg::UserValue>(value)) {}

         std::string name() const override;

         bool isBroadcast() const override
         {
            return (static_cast<Users>(value()) == Users::Unknown);
         }

         static std::shared_ptr<User> create(const Users& user)
         {
            return std::make_shared<User>(user);
         }

         static std::shared_ptr<User> create(const std::string& name);
      };

      class Settings
      {
      public:
         Settings(const std::shared_ptr<spdlog::logger>& logger = nullptr)
            : logger_(logger) {}

         bool loadFromFile(const std::string&);
         bool loadFromBuf(const std::string&);
         static std::string dump(const nlohmann::json&);

         DECLARE_SETTING(std::string, logFile);
         DECLARE_SETTING(unsigned, logLevel);
         DECLARE_SETTING(bool, dumpAPI);
         DECLARE_SETTING(nlohmann::json, ui);
         DECLARE_SETTING(nlohmann::json, armory);
         DECLARE_SETTING(nlohmann::json, bitcoin);
         DECLARE_SETTING(nlohmann::json, notify);

      private:
         std::shared_ptr<spdlog::logger>  logger_;
         nlohmann::json json_;
      };

}  // namespace imba

#endif // __IMBA_SETTINGS_H__
