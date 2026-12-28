#include "NotifyAdapter.h"
#include <atomic>
#include <spdlog/spdlog.h>
#include "WorkQueue/HttpWorker.h"
#include "Settings.h"

using namespace convo::msg;
using json = nlohmann::json;
using namespace imba;


NotifyAdapter::NotifyAdapter(const std::shared_ptr<spdlog::logger>& logger
   , const json& settings)
   : imba::Adapter(logger, imba::User::create(imba::Users::Notify), settings
      , settings.contains("dump_API") ? settings["dump_API"].get<bool>() : false)
{
   if (!settings.contains("tg")) {
      throw std::invalid_argument("[Notif] only tg is supported");
   }
   tgEndpoint_ = settings["tg"]["endpoint"].get<std::string>();
   tgBotToken_ = convo::HttpHandler::urlEncode(settings["tg"]["bot_token"].get<std::string>());
}

convo::ProcessingResult NotifyAdapter::process(const Envelope &env)
{
   if (!env.isRequest()) { return convo::ProcessingResult::Ignored; }
   pushResponse(user_, env, {});

   if (env.contentType == ContentType::text) {
      logger_->debug("[{}:process] #{}: {}", name(), env.foreignId(), env.message);
      if (env.message == "update_chat_ids") {
         processGetNewChatIds([this](const std::map<int64_t
            , std::string>& chats)
         {
            for (const auto chat : chats) {
               processSendText(chat.first, std::format("Hello, @{}!", chat.second));
               tgChatIds_.insert(chat.first);
            }
         });
         pushRequest(user_, user_, "update_chat_ids", ContentType::text
            , bus_clock::now() + std::chrono::seconds{ 300 });
      }
      else if (env.message.find("text:") == 0) {
         const auto& params = env.message.substr(5);
         const auto itColon = params.find(':');
         const auto& text = params.substr(itColon + 1);
         return processSendText(std::stoll(params.substr(0, itColon)), text);
      } else {
         logger_->warn("[{}:process] unknown request #{}: {}", name()
            , env.foreignId(), env.message);
         return convo::ProcessingResult::Ignored;
      }
      return convo::ProcessingResult::Success;
   } else { return convo::ProcessingResult::Error; }  //unsupported ct
}

std::shared_ptr<convo::Worker> NotifyAdapter::worker(const std::shared_ptr<convo::InData>&)
{
   return std::make_shared<convo::HttpWorker>(logger_, convo::MTLSsettings{}
      , dumpAPI_);
}

bool NotifyAdapter::start()
{
   if (processGetNewChatIds([this](const std::map<int64_t, std::string>& chats)
   {
      for (const auto chat : chats) {
         tgChatIds_.insert(chat.first);
      }
      //pushRequest(user_, user_, "text:0:started");
      logger_->debug("[{}:start] {} chat id[s] loaded", name(), tgChatIds_.size());
   }) == convo::ProcessingResult::Success) {
      pushRequest(user_, user_, "update_chat_ids", ContentType::text
         , bus_clock::now() + std::chrono::seconds{ 60 });
   }
   return imba::Adapter::start();
}

convo::ProcessingResult NotifyAdapter::processSendText(int64_t chatId
   , const std::string& text)
{
   if (!chatId) {
      if (tgChatIds_.empty()) {
         logger_->error("[{}:sendText] no chat ids while sending '{}'", name(), text);
         return convo::ProcessingResult::Error;
      }
      for (const auto& id : tgChatIds_) {
         processSendText(id, text);
      }
      return convo::ProcessingResult::Success;
   }
   const auto& httpPost = std::make_shared<convo::InHttpPost>();
   httpPost->url = tgEndpoint_ + tgBotToken_ + "/sendMessage";
   httpPost->headers = { {"Content-Type", "application/json"}};
   httpPost->data = json{ {"chat_id", chatId}, {"text", text}}.dump();
   processQueued(httpPost, [this](const std::shared_ptr<convo::OutData>& out)
   {
      const auto& response = std::dynamic_pointer_cast<convo::HttpOut>(out);
      if (!response || (response->code != 200)) {
         logger_->error("[{}:sendText] failed with {}: {}"
            , name(), (response ? response->code : 0)
            , (response ? response->response : "no response"));
         return convo::ProcessingResult::Error;
      }
      return convo::ProcessingResult::Ignored;
   });
   return convo::ProcessingResult::Success;
}

convo::ProcessingResult NotifyAdapter::processGetNewChatIds(const ChatsCb& cb)
{
   const auto& httpGet = std::make_shared<convo::InHttpGet>();
   httpGet->url = tgEndpoint_ + tgBotToken_ + "/getUpdates";
   processQueued(httpGet, [this, cb](const std::shared_ptr<convo::OutData>& out)
   {
      const auto& response = std::dynamic_pointer_cast<convo::HttpOut>(out);
      if (!response || (response->code != 200)) {
         logger_->error("[{}:getNewChatIds] failed with {}: {}"
            , name(), (response ? response->code : 0)
            , (response ? response->response : "no response"));
         cb({});
         return convo::ProcessingResult::Error;
      }
      try {
         const auto& msg = json::parse(response->response);
         if (!msg.contains("ok") || !msg["ok"].get<bool>()) {
            cb({});
            return convo::ProcessingResult::Error;
         }
         std::map<int64_t, std::string> result;
         const auto& tgSettings = settings_["tg"];
         std::unordered_set<std::string> usernames;
         if (tgSettings.contains("usernames") && tgSettings["usernames"]
            .is_array()) for (const auto& user : tgSettings["usernames"]) {
            usernames.insert(user.get<std::string>());
         }
         for (const auto& res : msg["result"]) {
            const auto& msgChat = res["message"]["chat"];
            if (!msgChat.contains("username")) { continue; }
            const auto& msgUser = msgChat["username"].get<std::string>();
            const auto chatId = msgChat["id"].get<int64_t>();
            if (!usernames.empty() && (usernames.find(msgUser) == usernames.end())) {
               pushRequest(user_, user_, "text:" + std::to_string(chatId) + ":"
                  + std::format("Username @{} is not allowed here", msgUser));
               continue;
            }
            if (tgChatIds_.find(chatId) == tgChatIds_.end()) {
               result[chatId] = msgUser;
            }
         }
         cb(result);
      }
      catch (const json::exception&) {
         cb({});
         return convo::ProcessingResult::Error;
      }
      return convo::ProcessingResult::Success;
   });
   return convo::ProcessingResult::Success;
}
