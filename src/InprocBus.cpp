#include "InprocBus.h"
#include <spdlog/spdlog.h>
#include "MessageBus/Adapter.h"

using namespace trdbot;

InprocBus::InprocBus(const std::shared_ptr<spdlog::logger>& logger)
   : logger_(logger), sysUser_(std::make_shared<convo::msg::UserSystem>())
{
   const auto& router = std::make_shared<convo::msg::Router>(logger);
   queue_ = std::make_shared<convo::msg::Queue>(router, logger, "main", 5000);
}

InprocBus::~InprocBus()
{
   queue_->terminate();
}

void InprocBus::addAdapter(const std::shared_ptr<convo::msg::Adapter>& adapter)
{
   queue_->bindAdapter(adapter);
   adapter->setQueue(queue_);
}

int InprocBus::run(const MainLoop& ml)
{
   if (!queue_ || !queue_->nbAdapters()) {
      if (!queue_) {
         logger_->critical("[msgbus] no queue created");
      }
      else {
         logger_->critical("[msgbus] no adapters attached to queue {}"
            , queue_->name());
      }
      return EXIT_FAILURE;
   }
   start();

   if (ml) {
      while (queue_->running() && ml());
      stop();
   }
   queue_->joinThread();
   return EXIT_SUCCESS;
}

void InprocBus::start()
{
   auto envStart = convo::msg::Envelope::makeBroadcast(sysUser_, "START"
      , convo::msg::ContentType::text);
   queue_->pushFill(envStart);
}

void InprocBus::stop()
{
   auto env = convo::msg::Envelope::makeRequest(sysUser_, sysUser_, "QUIT"
      , convo::msg::ContentType::text);
   queue_->pushFill(env);
}
