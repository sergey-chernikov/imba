#include <iostream>
#include <memory>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/daily_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#ifdef WIN32
#pragma comment(lib, "wldap32.lib" )
#pragma comment(lib, "crypt32.lib" )
#pragma comment(lib, "Ws2_32.lib")
#pragma warning(disable : 4005)
#define CURL_STATICLIB
#endif
#include <curl/curl.h>
#include <openssl/err.h>
#include "base/SignalsHandler.h"
#include "ArmoryBridgeAdapter.h"
#include "BitcoinAdapter.h"
#include "InprocBus.h"
#include "Settings.h"
#include "NotifyAdapter.h"
#include "UIAdapter.h"

using namespace convo::msg;

#ifdef WIN32_GUI
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PSTR lpCmdLine, int nCmdShow)
#else
int main(int argc, const char** argv)
#endif
{
   std::string arg1;
   auto logger = spdlog::stdout_color_mt("imba");

#ifdef WIN32_GUI
   arg1 = (char*)lpCmdLine;
#else
   if (argc != 2) {
      logger->critical("pass config file as an arg");
      return EXIT_FAILURE;
   }
   arg1 = argv[1];
#endif
   ERR_load_crypto_strings();

   srand(time(0));
   curl_global_init(CURL_GLOBAL_ALL);

#ifdef WIN32_GUI
   trdbot::Settings settings;
#else
   imba::Settings settings(logger);
#endif
   if (!settings.loadFromFile(arg1)) {
      return 1;
   }

#ifdef WIN32_GUI
   auto fileSink = std::make_shared<spdlog::sinks::daily_file_sink_mt>(settings.logFile(), 0, 0);
   auto logger = std::make_shared<spdlog::logger>("default", std::initializer_list<spdlog::sink_ptr>{fileSink});
#else
   if (!settings.logFile().empty()) {
      auto fileSink = std::make_shared<spdlog::sinks::daily_file_sink_mt>(settings.logFile(), 0, 0);
      logger = std::make_shared<spdlog::logger>("default", std::initializer_list<spdlog::sink_ptr>{fileSink});
   }
#endif
   const auto logLevel = static_cast<spdlog::level::level_enum>(settings.logLevel());
   logger->flush_on(logLevel);
   logger->set_pattern("[%D %H:%M:%S.%e] [%l](%t) %s:%#:%!: %v");
   logger->set_level(logLevel);

   logger->info("==================================start==================================");

   using namespace trdbot;
   try {
      InprocBus inprocBus(logger);

      convo::SignalsHandler::registerHandler([&inprocBus](int)
      {
         inprocBus.stop();
      });

      if (!settings.notify().is_null()) {
         inprocBus.addAdapter(std::make_shared<imba::NotifyAdapter>(logger
            , settings.notify()));
      }
      if (!settings.bitcoin().is_null()) {
         inprocBus.addAdapter(std::make_shared<imba::BitcoinAdapter>(logger
            , settings.bitcoin(), settings.dumpAPI()));
      }
      if (!settings.armory().is_null()) {
         inprocBus.addAdapter(std::make_shared<imba::ArmoryBridgeAdapter>(logger
            , settings.armory(), settings.dumpAPI()));
      }

      std::shared_ptr<imba::UIAdapter> ui;
#ifdef WIN32_GUI
         inprocBus.addAdapter(std::make_shared<UIAdapter>(logger, hInstance, nCmdShow
            , trdbot::User::create(trdbot::Users::UI)));
#else
         ui = std::make_shared<imba::UIAdapter>(logger);
#endif
      inprocBus.addAdapter(ui);
      return inprocBus.run([ui] { return ui->frameLoop(); } );
   }
   catch (const std::exception &e) {
      logger->critical("Failed to start: {}", e.what());
      curl_global_cleanup();
      return EXIT_FAILURE;
   }
}
