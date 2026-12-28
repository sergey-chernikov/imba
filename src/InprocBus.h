#ifndef TRDBOT_INPROC_BUS_H
#define TRDBOT_INPROC_BUS_H

#include <functional>
#include <memory>
#include "MessageBus/Bus.h"

namespace spdlog {
   class logger;
}

namespace trdbot {

   class InprocBus : public convo::msg::Bus
   {
   public:
      InprocBus(const std::shared_ptr<spdlog::logger>& logger);
      ~InprocBus() override;

      void addAdapter(const std::shared_ptr<convo::msg::Adapter>&) override;

      using MainLoop = std::function<bool()>;
      int run(const MainLoop& = nullptr);
      void start();
      void stop();

   private:
      const std::shared_ptr<spdlog::logger> logger_;
      std::shared_ptr<convo::msg::Queue>  queue_;
      std::shared_ptr<convo::msg::User>   sysUser_;
   };

}

#endif TRDBOT_INPROC_BUS_H
