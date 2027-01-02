#ifndef IMBA_UI_ADAPTER_H
#define IMBA_UI_ADAPTER_H

#include "CommonAdapter.h"
#include "Settings.h"

struct PositionsFrame;
struct BalancesFrame;
struct CandlesPlot;

namespace imba
{
   namespace ui {
      struct Balance;
      class Transactions;
      class Wallets;
      struct Widget;
   }

   class UIAdapter : public imba::Adapter
   {
   public:
#ifdef WIN32_GUI
      UIAdapter(const std::shared_ptr<spdlog::logger>&, , const nlohmann::json& settings
         , HINSTANCE, int nCmdShow);
#else
      UIAdapter(const std::shared_ptr<spdlog::logger>&, const nlohmann::json& settings);
#endif
      ~UIAdapter() override;

      convo::ProcessingResult process(const convo::msg::Envelope&) override;
      std::string name() const override { return "UI"; }

      bool frameLoop();

   private:
      bool stop() override;
#ifdef WIN32_GUI
      static void init(const HINSTANCE, const int nCmdShow);
#else
      static void init();
#endif
      static void deinit();
      void readSettings();

      bool processEvents();
      static void beginFrame();
      static void endFrame();
      void render(const imba::Users, ui::Widget&);
      void render(const imba::Users, uint32_t curBlock, ui::Wallets&);
      void render(const imba::Users, ui::Transactions&);
      static void render(const ui::Balance&, bool labels = false);
      void renderOrder(const imba::Users, ui::Widget&, const std::string& symbol);

      ui::Widget& getWidget(const std::shared_ptr<convo::msg::User>&);

      convo::msg::SeqId sendRequest(const imba::Users, const nlohmann::json&);
      std::pair<bool, bool> isAddressValid(const imba::Users, const char*);

   private:
      std::mutex  mtx_;
      uint32_t    nbEvents_{ 0 };
      bool  showFPS_{ false };
      bool  showDemo_{ false };
      std::mutex  mtxReqs_;
      std::unordered_map<std::string, bool>  addrValid_;
   };
} 
#endif	// IMBA_UI_ADAPTER_H
