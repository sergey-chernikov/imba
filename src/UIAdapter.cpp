#include "UIAdapter.h"
#include <atomic>
#include <deque>
#include <spdlog/spdlog.h>
#ifdef NULL_RENDER
#include <backends/imgui_impl_null.h>
#endif
#ifdef WIN32
#include <backends/imgui_impl_win32.h>
#include <backends/imgui_impl_win32.cpp>
#ifdef WIN32_GUI
#include <backends/imgui_impl_dx12.h>
#else
#include <GL/gl.h>
#endif
#include <backends/imgui_impl_opengl3.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <tchar.h>
#else
#endif
#include "base/SerDeser.h"
#include "ProtoUtils.h"
#include "Settings.h"

using namespace convo::msg;
using json = nlohmann::json;

namespace imba {
   namespace ui {
      static const std::chrono::microseconds usFrameTime{ 15237 };
      static const std::chrono::microseconds iconicFrameTime{ 234567 };

      static int width{ 0 };
      static int height{ 0 };
#ifdef WIN32
      struct WGL_WindowData { HDC hDC; };
      static WGL_WindowData mainWindow;
      static HWND          hWnd = 0;
      static WNDCLASSEXW   wc{};
      static HGLRC         hRC;          // Rendering context
#endif

      class String
      {
      public:
         String() : v_{} {}
         String(String& v) : v_(v.v_) {}
         String(const std::string& v) : v_(v) {}

         const String& operator=(const std::string& v)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            v_ = v;
            return *this;
         }
         bool operator==(const std::string& v) const
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return (v_ == v);
         }
         const std::string& operator+=(const std::string& v)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            v_ += v;
            return v_;
         }
         const std::string& operator()() const
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return v_;
         }
         void clear()
         {
            std::lock_guard<std::mutex> lock(mtx_);
            v_.clear();
         }
         
      private:
         std::string v_;
         mutable std::mutex   mtx_;
      };

      struct Balance
      {
         std::atomic_int64_t  confirmed{0};
         std::atomic_int64_t  confirming{0};
         std::atomic_int64_t  unconfirmed{0};
         std::atomic_int64_t  received{ 0 };
         std::atomic_uint32_t txN{ 0 };
         std::atomic_bool  loading{ true };

         const Balance& operator=(const Balance& v)
         {
            confirmed.store(v.confirmed.load());
            confirming.store(v.confirming.load());
            unconfirmed.store(v.unconfirmed.load());
            received.store(v.received.load());
            txN.store(v.txN.load());
            loading = false;
            return *this;
         }
         const Balance& operator+=(const Balance& v)
         {
            confirmed += v.confirmed;
            confirming += v.confirming;
            unconfirmed += v.unconfirmed;
            txN += v.txN;
            loading = false;
            return *this;
         }
         bool empty() const { return loading.load(); }

         void clear()
         {
            loading = true;
            confirmed = 0;
            confirming = 0;
            unconfirmed = 0;
            received = 0;
            txN = 0;
         }
      };

      struct Address
      {
         Address() {}
         Address(const Address& addr)
            : address(addr.address), updated(addr.updated), selected(addr.selected)
         {
            balance = addr.balance;
         }
         std::string address;
         bool     updated{ false };
         bool     selected{ false };
         Balance  balance;
      };
      
      class Addresses
      {
      public:
         using List = std::map<std::string, Address>;     //key is address id

         Addresses& operator=(const Addresses& addrs)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            data_ = addrs.data_;
            return *this;
         }

         Address& operator[](const std::string& id) noexcept
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_[id];
         }
         List& operator()() noexcept
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_;
         }
         void insert(const List& addresses)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            for (const auto& addr : addresses) {
               data_[addr.first] = addr.second;
            }
         }

      private:
         mutable std::mutex   mtx_;
         List          data_;
      };

      struct Wallet
      {
         Wallet() {}
         Wallet(const Wallet& w)
            : id(w.id()), desc(w.desc())
         {
            balance = w.balance;
            addresses = w.addresses;
         }

         String id;
         String desc;
         bool  selected{ false };
         Balance     balance;
         Addresses   addresses;
      };

      class Wallets
      {
      public:
         using List = std::vector<Wallet>;

         List& operator()()
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_;
         }
         Wallet& operator[](const std::string& walletId)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            for (auto& w : data_) {
               if (w.id == walletId) {
                  return w;
               }
            }
            throw std::out_of_range(walletId + " not found");
         }

         bool empty() const
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_.empty();
         }
         void append(const Wallet& w)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            balance_ += w.balance;
            data_.push_back(w);
         }
         void setBalance(const std::string& walletId, const Balance& bal)
         {
            try {
               auto& w = (*this)[walletId];
               w.balance = bal;
               balance_ += bal;
            }
            catch (const std::exception&) {}
         }
         const Balance& balance() const
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return balance_;
         }

      private:
         mutable std::mutex   mtx_;
         List  data_;
         Balance  balance_;
      };

      struct Widget
      {
         String name;
         String status;
         std::atomic_uint32_t curBlock{ 0 };
         Wallets  wallets;
      };

      static std::map<imba::Users, Widget>   widgets;
   }
}

using namespace imba;

void UIAdapter::render(uint32_t curBlock, ui::Wallets& wallets)
{
   static const ImGuiTreeNodeFlags rootFlags = ImGuiTreeNodeFlags_DrawLinesFull
      | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed;
   if (ImGui::TreeNodeEx(std::format("{}###Wallets", curBlock ?
      std::format("block#{}", curBlock) : "wallets").c_str(), rootFlags)) {
      if (wallets.empty()) {
         ImGui::SameLine(123);
         ImGui::Text("loading...");
      }
      else {
         render(wallets.balance(), false, true);
         static const ImGuiTreeNodeFlags walletFlags = ImGuiTreeNodeFlags_DrawLinesFull
            | ImGuiTreeNodeFlags_DefaultOpen;
         static const ImGuiTreeNodeFlags addrOpenFlags = ImGuiTreeNodeFlags_DrawLinesNone
            | ImGuiTreeNodeFlags_DefaultOpen;
         static const ImGuiTreeNodeFlags addrCloseFlags = ImGuiTreeNodeFlags_DrawLinesNone;
         int i = 0;
         for (auto& w : wallets()) {
            const bool walletExpanded = ImGui::TreeNodeEx(std::format("{}##wallet {}"
               , w.id(), i++).c_str(), walletFlags);
            render(w.balance);
            ImGui::Text(w.desc().c_str());

            if (walletExpanded) {
               int j = 0;
               for (auto& addr : w.addresses()) {
                  ImGui::PushID(j++);
                  if (ImGui::TreeNodeEx(addr.first.c_str(), addr.second.balance.confirmed
                     ? addrOpenFlags : addrCloseFlags)) {
                     render(addr.second.balance, addr.first.length() > 23);
                     if (addr.second.balance.confirmed) {
                        ImGui::Checkbox(std::format("##cb{}", j).c_str()
                           , &addr.second.selected);
                        ImGui::SameLine();
                     }
                     ImGui::Text(addr.second.address.c_str());
                     ImGui::TreePop();
                  }
                  ImGui::PopID();
               }
               ImGui::TreePop();
            }
         }
      }
      ImGui::TreePop();
   }
}

void imba::UIAdapter::render(const ui::Balance& bal, bool wrap, bool labels)
{
   if (!wrap) {
      ImGui::SameLine(230);
   }
   if (bal.empty()) {
      ImGui::Text("loading...");
   }
   else {
      if (labels || bal.confirmed || bal.confirming || bal.unconfirmed) {
         ImGui::Text(std::format("{}{}", labels ? "c:" : "  ", convo::FixedDecimalValue(8
            , bal.confirmed.load()).toString()).c_str());
      }
      if (labels || bal.confirming || bal.unconfirmed) {
         ImGui::SameLine();
         ImGui::Text(std::format("{}{}", labels ? "cg:" : "   ", convo::FixedDecimalValue(8
            , bal.confirming).toString()).c_str());
      }
      if (labels || bal.unconfirmed) {
         ImGui::SameLine();
         ImGui::Text(std::format("{}{}", labels ? "uc:" : "   ", convo::FixedDecimalValue(8
            , bal.unconfirmed).toString()).c_str());
      }
      if (bal.received) {
         ImGui::SameLine();
         ImGui::Text(std::format("recv:{}", convo::FixedDecimalValue(8, bal.received)
            .toString()).c_str());
      }
      if (bal.txN) {
         ImGui::SameLine();
         ImGui::Text(std::format("#:{}", bal.txN.load()).c_str());
      }
   }
}

void UIAdapter::render(const imba::Users u, ui::Widget& widget)
{
   const auto& status = widget.status();
   const auto& name = widget.name();
   const auto& title = status.empty() ? name : std::format("{} {}###{}", name
      , status, name);
   if (ImGui::Begin(title.c_str())) {
      if (ImGui::BeginTabBar((name + " TabBar").c_str())) {
         if (ImGui::BeginTabItem("Wallets")) {
            render(widget.curBlock.load(), widget.wallets);
            ImGui::Separator();
            if (ImGui::Button(" + ")) {
               //add wallet action
            }
            ImGui::EndTabItem();
         }
         if (ImGui::BeginTabItem("Send")) {
            ImGui::Text("TX entry should be here");
            ImGui::EndTabItem();
         }
         if (ImGui::BeginTabItem("Transactions")) {
            ImGui::Text("TX list should be here");
            ImGui::EndTabItem();
         }
         ImGui::EndTabBar();
      }
   }
   ImGui::End();
}

ui::Widget& UIAdapter::getWidget(const std::shared_ptr<convo::msg::User>& u)
{
   std::lock_guard<std::mutex> lock(mtx_);
   auto& widget = ui::widgets[u->value<imba::Users>()];
   if (widget.name().empty()) {
      widget.name = u->name();
   }
   return widget;
}

bool UIAdapter::processEvents()
{
#ifdef WIN32
   MSG msg;
   while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessage(&msg);
      ++nbEvents_;
      if (msg.message == WM_QUIT) {
         return false;
      }
   }
#else
   //TODO
#endif
   return true;
}

void UIAdapter::beginFrame()
{
#ifdef WIN32
#ifdef WIN32_GUI
   ImGui_ImplDX12_NewFrame();
#else
   ImGui_ImplOpenGL3_NewFrame();
#endif
   ImGui_ImplWin32_NewFrame();
#else //WIN32
   //TODO
#endif
   ImGui::NewFrame();
}

void UIAdapter::endFrame()
{
   ImGui::Render();

#ifdef WIN32
#ifdef WIN32_GUI
   ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData());
#else
   glViewport(0, 0, ui::width, ui::height);
   ImVec4 clear_color = ImVec4(0.45f, 0.55f, 0.60f, 1.00f);
   glClearColor(clear_color.x, clear_color.y, clear_color.z, clear_color.w);
   glClear(GL_COLOR_BUFFER_BIT);
   ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

   // Present
   SwapBuffers(ui::mainWindow.hDC);
#endif
#else //WIN32
   //TODO
#endif
}

#ifdef WIN32
#ifdef WIN32_GUI
LRESULT CALLBACK TestWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
   switch (msg) {
   case WM_PAINT:
   {
      PAINTSTRUCT ps;
      HDC hDc = BeginPaint(hWnd, &ps);
      FillRect(hDc, &ps.rcPaint, (HBRUSH)(COLOR_WINDOW + 1));
      EndPaint(hWnd, &ps);
      return 0;
   }
   case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
   default: break;
   }
   return DefWindowProc(hWnd, msg, wParam, lParam);
}
#else

bool CreateDeviceWGL(HWND hWnd, ui::WGL_WindowData* data)
{
   HDC hDc = GetDC(hWnd);
   PIXELFORMATDESCRIPTOR pfd = { 0 };
   pfd.nSize = sizeof(pfd);
   pfd.nVersion = 1;
   pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
   pfd.iPixelType = PFD_TYPE_RGBA;
   pfd.cColorBits = 32;

   const int pf = ::ChoosePixelFormat(hDc, &pfd);
   if (pf == 0) { return false; }
   if (::SetPixelFormat(hDc, pf, &pfd) == FALSE) { return false; }
   ReleaseDC(hWnd, hDc);

   data->hDC = ::GetDC(hWnd);
   if (ui::hRC) { return true; }
   // Create legacy context
   HGLRC tempRC = wglCreateContext(data->hDC);
   if (!tempRC) { ::ReleaseDC(hWnd, data->hDC); return false; }
   if (!wglMakeCurrent(data->hDC, tempRC)) {
      wglDeleteContext(tempRC);
      ReleaseDC(hWnd, data->hDC);
      return false;
   }

   // Get context version
   GLint major = 0, minor = 0;
   glGetIntegerv(0x821B, &major); // GL_MAJOR_VERSION
   glGetIntegerv(0x821C, &minor); // GL_MINOR_VERSION
   const char* gl_version_str = (const char*)glGetString(GL_VERSION);
   if (major == 0 && minor == 0) {
      sscanf_s(gl_version_str, "%d.%d", &major, &minor); // Query GL_VERSION in desktop GL 2.x, the string will start with "<major>.<minor>"
   }
   const GLuint gl_version = (GLuint)(major * 100 + minor * 10);

   // Keep temporary context: already OpenGL 3.0+.
   ui::hRC = tempRC;
   if (gl_version >= 300) { return true; }

   typedef HGLRC(WINAPI* PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC, HGLRC, const int*);
   const PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB = (PFNWGLCREATECONTEXTATTRIBSARBPROC)wglGetProcAddress("wglCreateContextAttribsARB");

   // GL 3.0
   const int attribs[] = {
       0x2091, 3,      // WGL_CONTEXT_MAJOR_VERSION_ARB
       0x2092, 0,      // WGL_CONTEXT_MINOR_VERSION_ARB
       0x9126, 0x0001, // WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB
       0
   };
   HGLRC newRC = nullptr;
   if (wglCreateContextAttribsARB) {
      newRC = wglCreateContextAttribsARB(data->hDC, 0, attribs);
   }
   // If we managed to create 3.0+ context: use that one and destroy the temporary OpenGL 2.x compatibility context.
   if (newRC) {
      wglMakeCurrent(nullptr, nullptr);
      wglDeleteContext(tempRC);
      ui::hRC = newRC;
      wglMakeCurrent(data->hDC, ui::hRC);
   }
   return true;
}

void CleanupDeviceWGL(HWND hWnd, ui::WGL_WindowData* data)
{
   wglMakeCurrent(nullptr, nullptr);
   ReleaseDC(hWnd, data->hDC);
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
   if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) { return true; }

   switch (msg) {
   case WM_SIZE:
      if (wParam != SIZE_MINIMIZED) {
         ui::width = LOWORD(lParam);
         ui::height = HIWORD(lParam);
      }
      return 0;
   case WM_SYSCOMMAND:
      if ((wParam & 0xfff0) == SC_KEYMENU) {// Disable ALT application menu
         return 0;
      }
      break;
   case WM_DESTROY:
      ::PostQuitMessage(0);
      return 0;
   }
   return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}
#endif
#endif

void UIAdapter::init()
{
   float mainScale = 1.0;
#ifdef NULL_RENDER
   ImGui_ImplNullPlatform_Init();
   ImGui_ImplNullRender_Init();
#endif
#ifdef WIN32_GUI
   const char wcName[] = "imba";
   WNDCLASS wc = { };
   wc.lpfnWndProc = TestWndProc; //WndProc;
   wc.hInstance = hInst;
   wc.lpszClassName = wcName;
   RegisterClass(&wc);

   hWnd_ = CreateWindowEx(0, // Optional window styles.
      wcName,                    // Window class
      "imba",             // Window text
      WS_OVERLAPPEDWINDOW,       // Window style
      // Size and position
      CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
      NULL,       // Parent window    
      NULL,       // Menu
      hInst, NULL // Additional application data
   );
   if (!hWnd_) {
      logger_->critical("[UI:FW] failed to create a window: {}", GetLastError());
      throw std::runtime_error("failed to create a window");
   }
   ShowWindow(hWnd_, nCmdShow);
   ImGui_ImplWin32_Init(hWnd_);

   ImGui_ImplDX12_InitInfo dxInfo{};
   dxInfo.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
   //ImGui_ImplDX12_Init(&dxInfo);
#elif WIN32
   ImGui_ImplWin32_EnableDpiAwareness();
   mainScale = ImGui_ImplWin32_GetDpiScaleForMonitor(::MonitorFromPoint(POINT{ 0, 0 }
      , MONITOR_DEFAULTTOPRIMARY));
   ui::wc = { sizeof(ui::wc), CS_OWNDC, WndProc, 0L, 0L, GetModuleHandle(nullptr)
      , nullptr, nullptr, nullptr, nullptr, L"imba", nullptr };
   RegisterClassExW(&ui::wc);
   ui::hWnd = CreateWindowW(ui::wc.lpszClassName, L"imba", WS_OVERLAPPEDWINDOW
      , 100, 100, (int)(1280 * mainScale), (int)(800 * mainScale), nullptr, nullptr
      , ui::wc.hInstance, nullptr);

   if (!CreateDeviceWGL(ui::hWnd, &ui::mainWindow)) {
      CleanupDeviceWGL(ui::hWnd, &ui::mainWindow);
      DestroyWindow(ui::hWnd);
      UnregisterClassW(ui::wc.lpszClassName, ui::wc.hInstance);
      throw std::runtime_error("failed to create WGL device");
   }
   wglMakeCurrent(ui::mainWindow.hDC, ui::hRC);
   ShowWindow(ui::hWnd, SW_SHOWDEFAULT);
   UpdateWindow(ui::hWnd);
#else
   //TODO
#endif
   IMGUI_CHECKVERSION();
   ImGui::CreateContext();
   ImGuiIO& io = ImGui::GetIO(); (void)io;
   io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;   // Enable Keyboard Controls

   ImGuiStyle& style = ImGui::GetStyle();
   ImGui::StyleColorsDark();
   //ImGui::StyleColorsLight();
   style.FrameRounding = 3.0f;
   style.GrabRounding = 3.0f;

   style.ScaleAllSizes(mainScale);        // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
   style.FontScaleDpi = mainScale;        // Set initial font scale. (in docking branch: using io.ConfigDpiScaleFonts=true automatically overrides this for every window depending on the current monitor)
#ifdef WIN32
   ImGui_ImplWin32_InitForOpenGL(ui::hWnd);
   ImGui_ImplOpenGL3_Init();
#endif
}

void UIAdapter::deinit()
{
#ifdef NULL_RENDER
   ImGui_ImplNullRender_Shutdown();
   ImGui_ImplNullPlatform_Shutdown();
#endif
#ifdef WIN32_GUI
   ImGui_ImplDX12_Shutdown();
#else
   ImGui_ImplOpenGL3_Shutdown();
#endif
#ifdef WIN32
   ImGui_ImplWin32_Shutdown();
#endif
   ImGui::DestroyContext();
#ifndef WIN32_GUI
   CleanupDeviceWGL(ui::hWnd, &ui::mainWindow);
   wglDeleteContext(ui::hRC);
   DestroyWindow(ui::hWnd);
   ui::hWnd = 0;
   UnregisterClassW(ui::wc.lpszClassName, ui::wc.hInstance);
   ui::wc = {};
#endif
}

#ifdef WIN32_GUI
UIAdapter::UIAdapter(const std::shared_ptr<spdlog::logger>& logger, HINSTANCE hInst
   , int nCmdShow)
   : convo::WorkerPool({ FrameWQ::create() }, 1, 1)
   , imba::Adapter(logger, imba::User::create(imba::Users::UI), {})
{
   init(hInst, nCmdShow);
}
#else
UIAdapter::UIAdapter(const std::shared_ptr<spdlog::logger>& logger)
   : imba::Adapter(logger, imba::User::create(imba::Users::UI), {})
{
   init();
}
#endif

UIAdapter::~UIAdapter()
{
   deinit();
}

convo::ProcessingResult UIAdapter::process(const Envelope &env)
{
   if (env.contentType == ContentType::capnp) try {
      auto reader = capn::flatReader(env.message);
      //logger_->debug("[{}:process] #{}: {}", name(), env.foreignId(), env.message);

      return convo::ProcessingResult::Ignored;
   } catch (const std::exception& e) {
      logger_->error("[{}:process] #{}: failed to parse: {}", name(), env.foreignId()
         , e.what());
      return convo::ProcessingResult::Error;
   } else if (env.contentType == ContentType::text) {
      if (env.message.find("block:") == 0) {
         const auto curBlock = std::stoul(env.message.substr(6));
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         widget.curBlock = curBlock;
      } else if (env.message.find("status:") == 0) {
         const auto& status = env.message.substr(7);
         auto& widget = getWidget(env.sender);
         widget.status = ": " + status;
      } else if (env.message.find("start:") == 0) {
         const auto& network = env.message.substr(6);
         auto& widget = getWidget(env.sender);
         widget.name += std::format(" ({})", network);
         widget.status = "...";
      } else {
         logger_->warn("[UI:process] unknown update #{} from {}: {}"
            , env.foreignId(), env.sender->name(), env.message);
         return convo::ProcessingResult::Ignored;
      }
   } else if (env.contentType == ContentType::json) try {
      const auto& msg = json::parse(env.message);
      if (msg.contains("wallets")) {
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         for (const auto& w : msg["wallets"]) {
            ui::Wallet wallet;
            wallet.id = w.get<std::string>();
            if (wallet.id().empty()) {
               wallet.desc = "<unnamed>";
            }
            widget.wallets.append(wallet);
         }
      } else if (msg.contains("wallet_balances")) {
         const auto& msgBal = msg["wallet_balances"];
         const auto& walletId = msgBal["id"].get<std::string>();
         const ui::Balance balance{ .confirmed = msgBal["trusted"].get<int64_t>()
            , .confirming = msgBal["immature"].get<int64_t>(), .unconfirmed =
            msgBal["pending"].get<int64_t>() };
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         widget.wallets.setBalance(walletId, balance);
      } else if (msg.contains("addresses")) {
         const auto& msgAddrs = msg["addresses"];
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         ui::Addresses::List addrList;
         uint32_t sumTxN = 0;
         for (const auto& msgAddr : msgAddrs["data"]) {
            ui::Address addr;
            addr.address = msgAddr["address"].get<std::string>();
            addr.balance.txN = msgAddr["txN"].get<uint32_t>();
            sumTxN += addr.balance.txN.load();
            addr.balance.received = msgAddr["received"].get<int64_t>();
            addrList[msgAddr["id"].get<std::string>()] = std::move(addr);
         }
         const auto& walletId = msgAddrs["wallet_id"].get<std::string>();
         auto& wallet = widget.wallets[walletId];
         wallet.addresses.insert(addrList);
         wallet.balance.txN = sumTxN;
      } else if (msg.contains("addr_balances")) {
         const auto& msgAddrBalances = msg["addr_balances"];
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         const auto& walletId = msgAddrBalances["wallet_id"].get<std::string>();
         auto& wallet = widget.wallets[walletId];
         for (const auto& addr : msgAddrBalances["data"]) {
            const auto& id = addr["id"].get<std::string>();
            const auto txN = addr["txN"].get<uint32_t>();
            const auto& confirmed = addr["confirmed"].get<int64_t>();
            const auto& unconfirmed = addr["unconfirmed"].get<int64_t>();
            const auto& addrStr = addr["address"].get<std::string>();
            auto& address = wallet.addresses[id];
            if (address.address.empty()) {
               address.address = addrStr;
               address.updated = true;
               address.balance.txN = txN;
               address.balance.confirmed = confirmed;
               address.balance.unconfirmed = unconfirmed;
               address.balance.loading = false;
            } else {
               address.updated = (address.balance.txN != txN) || (address.balance
                  .confirmed != confirmed) || (address.balance.unconfirmed != unconfirmed);
               if (address.updated) {
                  address.balance.txN = txN;
                  address.balance.confirmed = confirmed;
                  address.balance.unconfirmed = unconfirmed;
               }
            }
         }
      }
      else {
         logger_->warn("[UI:process] unknown update #{} from {}: {}"
            , env.foreignId(), env.sender->name(), env.message);
         return convo::ProcessingResult::Ignored;
      }
      return convo::ProcessingResult::Success;
   }
   catch (const std::exception&) {
      return convo::ProcessingResult::Error;
   } else { return convo::ProcessingResult::Error; }  //unsupported ct
   return convo::ProcessingResult::Success;
}

bool UIAdapter::frameLoop()
{
   const auto& frameStart = std::chrono::high_resolution_clock::now();
   if (!processEvents()) { return false; }

   auto& io = ImGui::GetIO();
   beginFrame();

   ImGui::ShowDemoWindow();

   ImGui::SetNextWindowBgAlpha(0.35f);
   if (ImGui::Begin("Frame rate")) {
      ImGui::Text("avg %.3f ms/frame = %.1f fps", 1000.0f / io.Framerate
         , io.Framerate);
   }
   ImGui::End();

   {
      std::lock_guard<std::mutex> lock(mtx_);
      for (auto& widget : ui::widgets) {
         render(widget.first, widget.second);
      }
   }
   endFrame();

#ifdef WIN32
   if (IsIconic(ui::hWnd)) {
      std::this_thread::sleep_for(ui::iconicFrameTime);
      return true;
   }
#endif
   const auto& frameProc = std::chrono::duration_cast<std::chrono::microseconds>
      (std::chrono::high_resolution_clock::now() - frameStart);

   if (frameProc < ui::usFrameTime) {
      std::this_thread::sleep_for(ui::usFrameTime - frameProc);
   } else if (frameProc > (ui::usFrameTime * 2)) {
      logger_->debug("[UI::render] excessive frame processing time: {:.3f}ms"
         , frameProc.count() / 1000.0);
   }
   return true;
}

bool imba::UIAdapter::stop()
{
   imba::Adapter::stop();
   logger_->debug("[UI::stop] processed {} events", nbEvents_);
   return true;
}
