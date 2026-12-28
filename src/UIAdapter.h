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
      class Wallets;
      struct Widget;
   }

   class UIAdapter : public imba::Adapter
   {
   public:
#ifdef WIN32_GUI
      UIAdapter(const std::shared_ptr<spdlog::logger>&, HINSTANCE, int nCmdShow);
#else
      UIAdapter(const std::shared_ptr<spdlog::logger>&);
#endif
      ~UIAdapter() override;

      convo::ProcessingResult process(const convo::msg::Envelope&) override;
      std::string name() const override { return "UI"; }
      ContentTypes supportedContent() const override {
         return { convo::msg::ContentType::text, convo::msg::ContentType::json
            , convo::msg::ContentType::capnp };
      }

      bool frameLoop();

   private:
      bool stop() override;
#ifdef WIN32_GUI
      static void init(const HINSTANCE, const int nCmdShow);
#else
      static void init();
#endif
      static void deinit();
      bool processEvents();
      static void beginFrame();
      static void endFrame();
      void render(const imba::Users, ui::Widget&);
      void render(uint32_t curBlock, ui::Wallets&);
      static void render(const ui::Balance&, bool wrap = false, bool labels = false);

      ui::Widget& getWidget(const std::shared_ptr<convo::msg::User>&);

   private:
      std::mutex  mtx_;
      uint32_t    nbEvents_{ 0 };
   };
} 
#endif	// IMBA_UI_ADAPTER_H
