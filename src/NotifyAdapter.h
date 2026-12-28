#ifndef IMBA_NOTIFY_ADAPTER_H
#define IMBA_NOTIFY_ADAPTER_H

#include <map>
#include <set>
#include "CommonAdapter.h"

namespace imba
{
   class NotifyAdapter : protected convo::WorkerPool, public imba::Adapter
   {
   public:
      NotifyAdapter(const std::shared_ptr<spdlog::logger>&, const nlohmann::json& settings);
      ~NotifyAdapter() override = default;

      convo::ProcessingResult process(const convo::msg::Envelope&) override;
      std::string name() const override { return "Notif"; }

   private:
      std::shared_ptr<convo::Worker> worker(const std::shared_ptr<convo::InData>&) override;
      bool start() override final;

      using ChatsCb = std::function<void(const std::map<int64_t, std::string>&)>;
      convo::ProcessingResult processGetNewChatIds(const ChatsCb&);
      convo::ProcessingResult processSendText(int64_t chatId, const std::string&);

   private:
      std::string tgEndpoint_;
      std::string tgBotToken_;
      std::set<int64_t> tgChatIds_;
   };
} 
#endif	// IMBA_NOTIFY_ADAPTER_H
