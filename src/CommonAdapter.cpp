#include "CommonAdapter.h"
#include <atomic>

using namespace convo::msg;
using json = nlohmann::json;

imba::Adapter::Adapter(const std::shared_ptr<spdlog::logger> &logger
   , const std::shared_ptr<User> &user, const json& settings, const bool dumpAPI)
   : logger_(logger), user_(user), settings_(settings), dumpAPI_(dumpAPI)
{}

bool imba::Adapter::processBroadcast(const Envelope& env)
{
   if (env.sender->isSystem()) {
      if (env.contentType == ContentType::text) {
         if (env.message == "START") {
            return start();
         }
         if ((env.message == "STOP") || (env.message == "QUIT")) {
            return stop();
         }
         else { return false; }
      }
   }
   return false;
}
