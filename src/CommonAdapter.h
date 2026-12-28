#ifndef IMBA_ADAPTER_H
#define IMBA_ADAPTER_H

#include <memory>
#include <nlohmann/json.hpp>
#include "MessageBus/Adapter.h"

namespace spdlog {
   class logger;
}

namespace imba
{
   class Adapter : public convo::msg::Adapter
   {
   public:
      Adapter(const std::shared_ptr<spdlog::logger>&
         , const std::shared_ptr<convo::msg::User>&, const nlohmann::json& settings
         , const bool dumpAPI = false);
      ~Adapter() override = default;

      bool processBroadcast(const convo::msg::Envelope&) override;

      ContentTypes supportedContent() const override {
         return { convo::msg::ContentType::text, convo::msg::ContentType::capnp };
      }
      Users supportedReceivers() const override { return { user_ }; }

   protected:
      virtual bool start() { running_ = true; return true; }
      virtual bool stop() { running_ = false; return false; }

   protected:
      const std::shared_ptr<spdlog::logger>   logger_;
      const std::shared_ptr<convo::msg::User> user_;
      const nlohmann::json	settings_;
      const bool dumpAPI_;
      std::atomic_bool  running_{ false };
   };
}	// namespace imba

#endif	// IMBA_ADAPTER_H
