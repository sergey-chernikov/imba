#ifndef IMBA_ARMORY_BRIDGE_ADAPTER_H
#define IMBA_ARMORY_BRIDGE_ADAPTER_H

#include <memory>
#include "CommonAdapter.h"

namespace Armory {
   namespace Bridge {
      class CppBridge;
   }
}
namespace spdlog {
   class logger;
}

namespace imba {
   class ArmoryBridgeAdapter : public imba::Adapter
   {
   public:
      ArmoryBridgeAdapter(const std::shared_ptr<spdlog::logger>&
         , const nlohmann::json& settings, bool dumpRPC);
      ~ArmoryBridgeAdapter() override = default;

      convo::ProcessingResult process(const convo::msg::Envelope&) override;
      bool processBroadcast(const convo::msg::Envelope&) override;

      ContentTypes supportedContent() const override {
         return { convo::msg::ContentType::text, convo::msg::ContentType::json
            , convo::msg::ContentType::capnp };
      }
      std::string name() const override { return "ArmoryBridge"; }

   protected:
      bool start() override;
      bool stop() override;
      void connect();
      void goOnline();

   protected:
      const std::shared_ptr<convo::msg::User>   uiUser_;
      //std::shared_ptr<Armory::Bridge::CppBridge>   bridge_;

      std::map<convo::msg::SeqId, convo::msg::Envelope>   requests_;
      std::mutex  mtx_;
   };
}  //namespace imba

#endif	// ARMORY_BRIDGE_ADAPTER_H
