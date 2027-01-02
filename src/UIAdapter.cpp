#include "UIAdapter.h"
#include <atomic>
#include <deque>
#include <unordered_set>
#include <spdlog/spdlog.h>
#ifdef NULL_RENDER
#include <backends/imgui_impl_null.h>
#endif
#ifdef WIN32
#include <timeapi.h>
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
      static const std::chrono::microseconds usFrameTime{ 23456 };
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
            : address(addr.address), updated(addr.updated)
            , selected(addr.selected), outpoints(addr.outpoints)
         {
            if (addr.label[0] != 0) {
               std::memcpy(label, addr.label, sizeof(label));
            }
            balance = addr.balance;
         }

         struct Outpoint {
            std::string txid;
            int      vout{ -1 };
            double   amount{ 0 };
         };
         std::string address;
         char label[128]{ "" };
         bool     updated{ false };
         bool     selected{ false };
         Balance  balance;
         std::vector<Outpoint>   outpoints;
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
         bool empty() const
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_.empty();
         }
         List selected() const
         {
            List result{};
            std::lock_guard<std::mutex> lock(mtx_);
            for (const auto& addr : data_) {
               if (addr.second.selected) {
                  result[addr.first] = addr.second;
               }
            }
            return result;
         }
         List spendable() const
         {
            List result{};
            std::lock_guard<std::mutex> lock(mtx_);
            for (const auto& addr : data_) {
               if (!addr.second.outpoints.empty()) {
                  result[addr.first] = addr.second;
               }
            }
            return result;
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
         List                 data_;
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

         bool  newAddrIsActive{ false };
         char  importAddr[64]{ "" };
         char  addrLabel[128]{ "" };
         const char* addrTypes[4] = { "legacy", "p2sh-segwit", "bech32", "bech32m"};
         int addrTypeSel{ 2 };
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
         using ByWallet = std::unordered_map<std::string, Addresses::List>;
         ByWallet selected() const
         {
            ByWallet result;
            std::lock_guard<std::mutex> lock(mtx_);
            for (const auto& w : data_) {
               const auto& walletId = w.id();
               for (const auto& addr : w.addresses.selected()) {
                  result[walletId][addr.first] = addr.second;
               }
            }
            return result;
         }
         ByWallet spendable() const
         {
            ByWallet result;
            std::lock_guard<std::mutex> lock(mtx_);
            for (const auto& w : data_) {
               const auto& walletId = w.id();
               for (const auto& addr : w.addresses.spendable()) {
                  result[walletId][addr.first] = addr.second;
               }
            }
            return result;
         }

         bool empty() const
         {
            std::lock_guard<std::mutex> lock(mtx_);
            if (data_.empty()) { return true; }
            bool ea = true;
            for (const auto& w : data_) {
               ea &= w.addresses.empty();
            }
            return ea;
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

         std::atomic_bool  newEvent{ false };
         bool expandAllAddresses{ false };

      private:
         mutable std::mutex   mtx_;
         List  data_;
         Balance  balance_;
      };

      struct Transaction
      {
         Transaction() {}
         Transaction(const Transaction& tx) { operator=(tx); }
         Transaction& operator=(const Transaction& tx)
         {
            id = tx.id; cat = tx.cat; outs = tx.outs; dets = tx.dets;
            label = tx.label; amount = tx.amount; fee = tx.fee;
            nbConf.store(tx.nbConf.load());
            confirmed = tx.confirmed; ts = tx.ts; strTS = tx.strTS;
            return *this;
         }

         enum class Category : uint8_t {
            unknown,
            receive,
            send,
            cancelled
         };
         struct Output {
            Category    cat;
            int         vout{ -1 };
            std::string address;
            double      amount{ 0 };
         };
         struct Details {
            struct Input {
               std::string txId;
               int vout{ -1 };
            };
            struct Output {
               double      amount{ 0 };
               std::string address;
               std::string type;
            };
            bool     requested{ false };
            unsigned vsz{ 0 }, sz{ 0 };
            unsigned weight{ 0 };
            unsigned locktime{ 0 };
            uint32_t blockHeight{ 0 };
            int32_t  blockIndex{ -1 };
            std::chrono::system_clock::time_point blockTime;
            std::string wtxid{};
            std::vector<Input>   inputs;
            std::vector<Output>  outputs;

            bool empty() const { return (!vsz && !sz); }
         };
         std::string id;
         Category    cat{ Category::unknown };
         std::vector<Output>  outs;
         Details     dets{};
         std::string label;
         double      amount{ 0 };
         double      fee{ 0 };
         std::atomic_uint32_t nbConf;
         bool        confirmed{ false };
         std::chrono::system_clock::time_point  ts;
         std::string strTS;
         bool        focusMe{ false };
         bool        expanded{ false };

         void merge(const Transaction& tx)
         {
            if (tx.cat == Category::cancelled) {
               operator=(tx);
               return;
            }
            if (label.empty() && !tx.label.empty()) { label = tx.label; }
            amount += tx.amount;
            if (tx.fee < fee) { fee = tx.fee; }
            for (const auto& out : tx.outs) {
               if (cat != out.cat) { cat = Category::unknown; }
               outs.push_back(out);
            }
         }
      };

      class Transactions
      {
      public:
         using List = std::vector<Transaction>;

         List& operator()()
         {
            std::lock_guard<std::mutex> lock(mtxTXs_);
            return txs_;
         }
         int operator[](const std::string& txid) const
         {
            std::lock_guard<std::mutex> lock(mtxTXs_);
            for (int i = 0; i < txs_.size(); ++i) {
               if (txid == txs_.at(i).id) { return i; }
            }
            return -1;
         }
         Transaction& operator[](int i)
         {
            std::lock_guard<std::mutex> lock(mtxTXs_);
            if ((i < 0) || (i >= txs_.size())) {
               throw std::out_of_range("invalid idx");
            }
            return txs_[i];
         }
         unsigned count() const
         {
            std::lock_guard<std::mutex> lock(mtxTXs_);
            return (unsigned)txs_.size();
         }
         std::mutex& mtx() const { return mtxTXs_; }

         List& ext()
         {
            std::lock_guard<std::mutex> lock(mtxExtTXs_);
            return extTXs_;
         }
         Transaction& ext(const std::string& txid, bool lock = true)
         {
            if (lock) { mtxExtTXs_.lock(); }
            for (auto& tx : extTXs_) {
               if (txid == tx.id) {
                  if (lock) { mtxExtTXs_.unlock(); }
                  return tx;
               }
            }
            if (lock) { mtxExtTXs_.unlock(); }
            throw std::out_of_range("unknown txid " + txid);
         }
         void ext(const std::vector<Transaction>& txs)
         {
            std::lock_guard<std::mutex> lock(mtxExtTXs_);
            for (const auto& tx : txs) try {
               auto& extTX = ext(tx.id, false);
               extTX = tx;
            } catch (const std::out_of_range&) {
               extTXs_.push_back(tx);
            }
         }

         void insert(const std::vector<Transaction>& txs)
         {
            std::lock_guard<std::mutex> lock(mtxTXs_);
            for (const auto& tx : txs) {
               if (txIds_.find(tx.id) == txIds_.end()) {
                  txIds_.insert(tx.id);
                  if (txs.size() > 1) {
                     txs_.push_back(tx);
                  } else {
                     txs_.insert(txs_.cbegin(), tx);
                  }
               } else {
                  auto it = std::find_if(txs_.begin(), txs_.end()
                     , [tx](const Transaction& t) { return (t.id == tx.id); });
                  if (it == txs_.end()) { txs_.push_back(tx); }
                  else { it->merge(tx); }
               }
            }
            if (txs.size() > 1) {
               std::sort(txs_.begin(), txs_.end(), [](const Transaction& a
                  , const Transaction& b) { return (a.ts > b.ts); });
            }
         }
         void incNbConf()
         {
            for (auto& tx : txs_) {
               if (tx.cat != Transaction::Category::cancelled) {
                  tx.nbConf++;
               }
               if (!tx.confirmed && (tx.nbConf > 1)) {
                  tx.confirmed = true;
               }
            }
            for (auto& tx : extTXs_) {
               tx.nbConf++;
            }
         }

         std::atomic_bool  newEvent{ false };
         bool  showReceived{ true };
         bool  showSent{ true };
         bool  expandAll{ false };
         char searchBuf[65]{ "" };
         unsigned found{ 0 };

      private:
         mutable std::mutex   mtxTXs_, mtxExtTXs_;
         List                 txs_, extTXs_;
         std::unordered_set<std::string>  txIds_;
      };

      struct Order
      {
         struct Output {
            double   inputAmount{ 0 };
            char     inputAddress[42]{ "" };
            bool     isAddrValid{ false };
            bool     addrValidationInProgress{ false };
         };
         struct Input : public Address::Outpoint {
            std::string wallet;
         };
         std::vector<Output>  outs{ Output{} };
         std::vector<Input>   inputs;
         std::unordered_map<std::string, std::array<char, 64>> inWallets;
         std::string changeAddr;
         double   change{ 0 };
         double   fee{ 0 };
         bool     rbf{ true };
         bool     subFee{ true };
         float    feePerByte{ 1 };
         std::atomic_bool     feeEstInProgress{ false };
         std::atomic_uint32_t vsize{ 0 };
         bool     startSending{ false };
         bool     sending{ false };
         String   status;
         String   errMsg;

         std::pair<double, Addresses::List> selectInputs(double amount
            , const Wallets::ByWallet& byWallet)
         {
            Addresses::List result;
            inputs.clear();
            inWallets.clear();
            double filledAmount = 0;
            if (byWallet.empty() || !amount) {
               return { filledAmount, result };
            }
            for (const auto& byW : byWallet) {
               inWallets[byW.first] = {};
               for (const auto& addr : byW.second) {
                  Address a{};
                  a.address = addr.second.address;
                  std::memcpy(a.label, addr.second.label, sizeof(a.label));
                  for (const auto& outp : addr.second.outpoints) {
                     filledAmount += outp.amount;
                     a.outpoints.push_back(outp);
                     inputs.push_back({ outp, byW.first });
                     if (filledAmount >= amount) { break; }
                  }
                  result[addr.first] = a;
                  if (filledAmount >= amount) { break; }
               }
               if (filledAmount >= amount) { break; }
            }
            return { filledAmount, result };
         }
         json toJson(const std::string& fallbackAddr = {}, const std::string&
            chgAddr = {}) const
         {
            json msgPasswords = json::array({});
            for (const auto& w : inWallets) {
               msgPasswords.push_back({ {"wallet", w.first}, {"password"
                  , w.second.data()}});
            }
            json msgInputs = json::array({});
            for (const auto& input : inputs) {
               msgInputs.push_back({ {"txid", input.txid}, {"vout", input.vout}
                  , {"amount", convo::FixedDecimalValue(input.amount, 8).toDouble()}
                  , {"wallet", input.wallet}});
            }
            json msgOutputs = json::array({});
            for (const auto& out : outs) {
               msgOutputs.push_back({ {"amount", convo::FixedDecimalValue(out.inputAmount
                  , 8).toDouble()}, {"address", ((out.inputAddress[0] == 0) &&
                     !fallbackAddr.empty()) ? fallbackAddr : out.inputAddress}});
            }
            return { {"change", {{"address", (changeAddr.empty() && !chgAddr.empty())
               ? chgAddr : changeAddr}, {"amount", convo::FixedDecimalValue(change, 8).toDouble()}}}
               , {"fpb", feePerByte}, {"fee", convo::FixedDecimalValue(fee, 8).toDouble()}
               , {"inputs", msgInputs}, {"outputs", msgOutputs}
               , {"passwords", msgPasswords}, {"RBF", rbf}};
         }
         double outputSum() const
         {
            double result = fee;
            for (const auto& out : outs) {
               result += out.inputAmount;
            }
            return result;
         }
         bool isValid() const
         {
            if (!fee) { return false; }
            if (inputs.empty()) { return false; }
            const auto outSum = outputSum();
            if (!outSum) { return false; }
            if (!inputs.empty()) {
               double inAmount = 0;
               for (const auto& in : inputs) { inAmount += in.amount; }
               if (inAmount < outSum) { return false; }
            }
            for (const auto& out : outs) {
               if (out.inputAddress[0] == 0) { return false; }
            }
            return true;
         }
         void stopAddressValidation(const std::string& address, bool isValid)
         {
            for (auto& out : outs) {
               if (address == out.inputAddress) {
                  out.addrValidationInProgress = false;
                  out.isAddrValid = isValid;
               }
            }
         }
      };

      struct Configuration
      {
         struct Config {
            double   amountStep{ 0.001 };
            double   feeStep{ 0.000001 };
            char fmtAmount[5] = "%.8f";
         };

         auto& operator()()
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_;
         }
         auto& operator[](const std::string& symbol)
         {
            std::lock_guard<std::mutex> lock(mtx_);
            return data_[symbol];
         }
         void clear()
         {
            std::lock_guard<std::mutex> lock(mtx_);
            data_.clear();
         }
         std::vector<std::string> symbols() const
         {
            std::vector<std::string> result;
            std::lock_guard<std::mutex> lock(mtx_);
            result.reserve(data_.size());
            for (const auto& cfg : data_) { result.push_back(cfg.first); }
            return result;
         }

      private:
         mutable std::mutex   mtx_;
         std::map<std::string, Config> data_{ {"BTC", Config{}} };
      };

      struct Widget
      {
         String name;
         String status;
         std::atomic_uint32_t curBlock{ 0 };
         Configuration  config;
         Wallets        wallets;
         Transactions   transactions;
         Order          order;
         std::atomic_bool  newEvent{ false };
      };

      static std::map<imba::Users, Widget>   widgets;
   }
}

using namespace imba;

void UIAdapter::render(imba::Users u, uint32_t curBlock, ui::Wallets& wallets)
{
   static const ImGuiTreeNodeFlags rootFlags = ImGuiTreeNodeFlags_DrawLinesFull
      | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_Leaf;
   static const auto lineH = ImGui::GetTextLineHeightWithSpacing();
   if (ImGui::TreeNodeEx(std::format("{}###Wallets", curBlock ?
      std::format("block# {}", curBlock) : "wallets").c_str(), rootFlags)) {
      if (wallets.empty()) {
         ImGui::SameLine(123);
         ImGui::Text("loading...");
      }
      else {
         ImGui::SameLine(237);
         render(wallets.balance(), true);
         static const ImGuiTreeNodeFlags walletFlags = ImGuiTreeNodeFlags_DrawLinesFull;
         int i = 0;
         for (auto& w : wallets()) {
            const auto& walletId = w.id();
            const bool walletExpanded = ImGui::TreeNodeEx(std::format("{}##wallet {}"
               , walletId, i++).c_str(), walletFlags);
            ImGui::SameLine(237);
            render(w.balance);
            if (!w.desc().empty()) {
               ImGui::SetNextItemWidth(lineH * 16);
               ImGui::Text(w.desc().c_str());
            }
            if (walletExpanded) {
               ImGui::SameLine();
               ImGui::Checkbox(std::format("*##w {} cb", walletId).c_str()
                  , &wallets.expandAllAddresses);
               ImGui::SetItemTooltip("Expand all addresses");
               ImGui::SameLine();
               const bool newAddrActive = w.newAddrIsActive;
               if (newAddrActive) {
                  ImGui::BeginDisabled();
               }
               if (ImGui::Button(" + ##add addr")) {
                  w.newAddrIsActive = true;
               }
               ImGui::SetItemTooltip("Create or import address");
               if (newAddrActive) {
                  ImGui::EndDisabled();
               }
               if (w.newAddrIsActive) {
                  if (ImGui::Button("New")) {
                     sendRequest(u, { {"new_address", {{"label", w.addrLabel}
                     , {"wallet", walletId}, {"type", w.addrTypes[w.addrTypeSel]}}}});
                     w.newAddrIsActive = false;
                  }
                  ImGui::SameLine();
                  static const ImGuiComboFlags comboFlags = ImGuiComboFlags_HeightSmall
                     | ImGuiComboFlags_WidthFitPreview | ImGuiComboFlags_PopupAlignLeft;
                  if (ImGui::BeginCombo("##addr type", w.addrTypes[w.addrTypeSel], comboFlags)) {
                     for (int n = 0; n < IM_COUNTOF(w.addrTypes); n++) {
                        const bool isSelected = (w.addrTypeSel == n);
                        if (ImGui::Selectable(w.addrTypes[n], isSelected)) {
                           w.addrTypeSel = n;
                        }
                        if (isSelected) { ImGui::SetItemDefaultFocus(); }
                     }
                     ImGui::EndCombo();
                  }
                  ImGui::SameLine();
                  ImGui::SetNextItemWidth(lineH * 15);
                  ImGui::InputTextWithHint("##import addr", "<put address here>"
                     , w.importAddr, sizeof(w.importAddr));
                  ImGui::SameLine();
                  ImGui::SetNextItemWidth(lineH * 12);
                  ImGui::InputTextWithHint("##import addr label", "address label (optional)"
                     , w.addrLabel, sizeof(w.addrLabel));
                  ImGui::SameLine();
                  const auto [addrValid, requestSent] = isAddressValid(u, w.importAddr);
                  if (!addrValid) {
                     ImGui::BeginDisabled();
                  }
                  if (ImGui::Button("Import")) {
                     sendRequest(u, { {"import_address", {{"address", w.importAddr}
                        , {"label", w.addrLabel}, {"wallet", walletId}}}});
                     w.newAddrIsActive = false;
                     std::lock_guard<std::mutex> lock(mtxReqs_);
                     addrValid_.clear();
                  }
                  if (!addrValid) {
                     ImGui::EndDisabled();
                  }
               }
               ImGui::BeginChild("ChildWlt", ImVec2(ImGui::GetContentRegionAvail().x
                  , ImGui::GetContentRegionAvail().y - lineH * 1.6));
               int j = 0;
               for (auto& addr : w.addresses()) {
                  ImGuiTreeNodeFlags addrFlags = ImGuiTreeNodeFlags_DrawLinesNone
                     | ImGuiTreeNodeFlags_FramePadding;
                  if (addr.second.balance.confirmed || wallets.expandAllAddresses) {
                     addrFlags |= ImGuiTreeNodeFlags_DefaultOpen;
                  }
                  ImGui::PushID(j++);
                  const bool addrExpanded = ImGui::TreeNodeEx(addr.first.c_str()
                     , addrFlags);
                  ImGui::SameLine();
                  ImGui::SetNextItemWidth(lineH * 16);
                  if (ImGui::InputText(std::format("##label {}", j).c_str()
                     , addr.second.label, sizeof(addr.second.label)
                     , ImGuiInputTextFlags_EnterReturnsTrue)) {
                     sendRequest(u, { {"set_label", {{"address", addr.second.address}
                        , {"label", addr.second.label}}} });
                  }
                  if (addrExpanded) {
                     const auto& bal = addr.second.balance;
                     if (bal.txN || bal.confirmed || bal.received || bal.unconfirmed) {
                        ImGui::SameLine();
                        render(bal);
                     }
                     if (addr.second.balance.confirmed) {
                        ImGui::Checkbox(std::format("##cb{}", j).c_str()
                           , &addr.second.selected);
                        ImGui::SameLine();
                     }
                     ImGui::Text(addr.second.address.c_str());
                     ImGui::SameLine();
                     if (ImGui::Button(std::format("Copy##ca {}", j).c_str())) {
                        ImGui::LogToClipboard();
                        ImGui::LogText(addr.second.address.c_str());
                        ImGui::LogFinish();
                     }
                     ImGui::TreePop();
                  }
                  ImGui::PopID();
               }
               ImGui::EndChild();
               ImGui::TreePop();
            } else { //wallet isn't expanded
               w.newAddrIsActive = false;
            }
         }
      }
      ImGui::TreePop();
   }
}

void UIAdapter::render(const ui::Balance& bal, bool labels)
{
   if (bal.empty()) {
      ImGui::Text("loading...");
   }
   else {
      if (labels || bal.confirmed) {
         static const bool checked = true;
         ImGui::BeginDisabled();
#if 0
         ImGui::PushStyleColor(ImGuiCol_CheckMark, ImGui::GetStyle().Colors[ImGuiCol_Text]);
         ImGui::PushStyleColor(ImGuiCol_CheckboxSelectedBg, ImGui::GetStyle().Colors[ImGuiCol_WindowBg]);
         ImGui::Checkbox("##dummy", (bool*)&checked);
         ImGui::PopStyleColor(), ImGui::PopStyleColor();
#else
         ImGui::Text("!");
#endif
         ImGui::EndDisabled();
         ImGui::SameLine();
         ImGui::Text(convo::FixedDecimalValue(8, bal.confirmed.load()).toString().c_str());
      }
      if (labels && bal.confirming) {
         ImGui::SameLine();
         if (labels) {
            ImGui::Text("?");
            ImGui::SameLine();
         }
         ImGui::Text(convo::FixedDecimalValue(8, bal.confirming).toString().c_str());
      }
      if (labels || bal.unconfirmed) {
         ImGui::SameLine();
         if (labels || !bal.confirmed) {
            ImGui::Text("\u0085");
         } else {
            ImGui::Text("+");
         }
         ImGui::SameLine();
         ImGui::Text(convo::FixedDecimalValue(8, bal.unconfirmed).toString().c_str());
      }
      if (bal.txN) {
         ImGui::SameLine();
         ImGui::BeginDisabled();
         ImGui::Text("#tx:");
         ImGui::EndDisabled();
         ImGui::SameLine();
         ImGui::Text("%u", bal.txN.load());
      }
      if (bal.received && !bal.confirmed) {
         ImGui::SameLine();
         ImGui::BeginDisabled();
         ImGui::Text(std::format("<({})", convo::FixedDecimalValue(8, bal.received)
            .toString()).c_str());
         ImGui::EndDisabled();
      }
   }
}

void UIAdapter::renderOrder(const imba::Users u, ui::Widget& w, const std::string& symbol)
{
   static const auto lineH = ImGui::GetTextLineHeightWithSpacing();
   ui::Wallets::ByWallet spendable;
   const auto& selected = w.wallets.selected();
   if (selected.empty()) {
      spendable = w.wallets.spendable();
      if (spendable.empty()) {
         ImGui::Text("No spendable wallets found");
      } else {
         for (const auto& byWallet : spendable) {
            ImGui::Text("< wallet %s:", byWallet.first.c_str());
            ImGui::SameLine();
            ImGui::Text(convo::FixedDecimalValue(8, w.wallets[byWallet.first]
               .balance.confirmed).toString().c_str());
         }
      }
   } else {
      for (const auto& byWallet : selected) {
         for (const auto& addr : byWallet.second) {
            ImGui::Text("< %s:", byWallet.first.c_str());
            ImGui::SameLine();
            ImGui::Text(convo::FixedDecimalValue(8, addr.second.balance.confirmed)
               .toString().c_str());
            ImGui::SameLine();
            ImGui::Text(addr.second.address.c_str());
            if (addr.second.label[0] != 0) {
               ImGui::SameLine();
               ImGui::Text("(%s)", addr.second.label);
            }
         }
      }
   }
   ImGui::Separator();
   int rmOutput = -1;
   const auto& config = w.config[symbol];
   for (int i = 0; i < w.order.outs.size(); ++i) {
      auto& out = w.order.outs[i];
      ImGui::SetNextItemWidth(lineH * 8);
      if (ImGui::InputDouble(std::format("##amount {}", i).c_str(), &out.inputAmount
         , config.amountStep, 0.00000001, config.fmtAmount)) {
         out.inputAmount = std::abs(out.inputAmount);
         //const auto outSum = w.order.outputSum();
         const auto& selInputs = w.order.selectInputs(out.inputAmount
            , selected.empty() ? spendable : selected);
      }
      ImGui::SameLine();
      ImGui::Text("->");
      ImGui::SameLine();
      const bool addrValidationInProgress = out.addrValidationInProgress;
      if (addrValidationInProgress) {
         ImGui::BeginDisabled();
      }
      ImGui::SetNextItemWidth(lineH * 16);
      if (ImGui::InputTextWithHint(std::format("##addr {}", i).c_str(), "output address"
         , out.inputAddress, sizeof(out.inputAddress), ImGuiInputTextFlags_EnterReturnsTrue)) {
         std::pair{out.isAddrValid, out.addrValidationInProgress} = isAddressValid(u, out.inputAddress);
      }
      if (addrValidationInProgress) {
         ImGui::EndDisabled();
      }
      if (i > 0) {
         ImGui::SameLine();
         if (ImGui::Button(std::format(" - ##rm {}", i).c_str())) {
            rmOutput = i;
         }
      }
   }
   if (rmOutput > 0) {
      w.order.outs.erase(w.order.outs.begin() + rmOutput);
   }
   if (ImGui::Button(" + ##add out")) {
      w.order.outs.push_back({});
   }
   ImGui::SameLine();
   ImGui::Checkbox("RBF", &w.order.rbf);
   ImGui::SameLine();
   if (ImGui::Button("Use available balance")) {
      double inputsSum = 0;
      for (const auto& byWallet : (selected.empty() ? spendable : selected)) {
         for (const auto& addr : byWallet.second) {
            inputsSum += convo::FixedDecimalValue(8, addr.second.balance.confirmed)
               .toDouble();
         }
      }
      if (w.order.subFee && (inputsSum > w.order.fee)) {
         inputsSum -= w.order.fee;
      }
      w.order.outs[0].inputAmount = inputsSum;
      if (w.order.outs.size() > 1) {
         for (int j = 1; j < w.order.outs.size(); ++j) {
            w.order.outs[0].inputAmount -= w.order.outs[j].inputAmount;
         }
      }
   }
   ImGui::SameLine();
   ImGui::Checkbox("Subtract fee:", &w.order.subFee);
   ImGui::SetNextItemWidth(lineH * 8);
   if (ImGui::InputDouble("##fee", &w.order.fee, config.feeStep, 0.00000001
      , config.fmtAmount)) {
      w.order.fee = std::abs(w.order.fee);
   }
   ImGui::SameLine();
   const bool feeEstInProgress = w.order.feeEstInProgress;
   if (feeEstInProgress) {
      ImGui::BeginDisabled();
   }
   if (ImGui::Button("Auto")) {
      auto& addrs = w.wallets().begin()->addresses();
      const auto& fallbackAddr = addrs.begin()->second.address;
      const auto& changeAddr = (addrs.size() > 1) ? (++addrs.begin())->second.address
         : fallbackAddr;
      w.order.selectInputs(w.order.outputSum(), selected.empty() ? spendable : selected);
      sendRequest(u, { {"estimate_fee", w.order.toJson(fallbackAddr, changeAddr)} });
      w.order.feeEstInProgress = true;
   }
   if (feeEstInProgress) {
      ImGui::EndDisabled();
   }
   if (w.order.vsize) {
      ImGui::SameLine();
      ImGui::BeginDisabled();
      ImGui::Text("= vsize:");
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::Text("%u", w.order.vsize.load());
      ImGui::SameLine();
      ImGui::BeginDisabled();
      ImGui::Text("*");
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::SetNextItemWidth(lineH * 5);
      if (ImGui::InputFloat("sat/vB", &w.order.feePerByte, 0.1, 1.0, "%.2f")) {
         w.order.feePerByte = std::max(0.01f, w.order.feePerByte);
         w.order.fee = w.order.feePerByte * w.order.vsize.load() / 1e8;
      }
   }
   ImGui::Separator();
   if (w.order.sending) {
      if (ImGui::Button("Cancel")) {
         w.order.status = "cancelling...";
         w.order.sending = false;   //TODO: put some request here instead
      }
   } else {
      const bool isTXvalid = w.order.isValid();
      const bool isSending = w.order.startSending;
      if (isTXvalid) {
         w.order.errMsg.clear();
      }
      if (isSending || !isTXvalid) {
         ImGui::BeginDisabled();
      }
      if (ImGui::Button("Send")) {
         w.order.startSending = true;
      }
      if (isSending || !isTXvalid) {
         ImGui::EndDisabled();
      }
      int j = 0;
      if (w.order.startSending) {
         for (auto& wlt : w.order.inWallets) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(lineH * 8);
            if (ImGui::InputTextWithHint(std::format("##password {}", j).c_str()
               , std::format("wallet {} password", wlt.first).c_str()
               , wlt.second.data(), wlt.second.size()
               , ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_Password)) {
               if (j == (w.order.inWallets.size() - 1)) {
                  w.order.sending = true;
                  w.order.status = "signing...";
                  for (auto& inW : w.order.inWallets) {
                     std::memset(inW.second.data(), 0, inW.second.size());
                  }
               } else {
                  ImGui::SetKeyboardFocusHere(1);
               }
            }
            ++j;
         }
         if (j && (w.order.inWallets.cbegin()->second[0] == 0)) {
            ImGui::SetKeyboardFocusHere(-j);
         }
      }
   }
   if (!w.order.status().empty()) {
      ImGui::Text(w.order.status().c_str());
   }
   if (!w.order.errMsg().empty()) {
      //TODO: set red background
      ImGui::Text(w.order.errMsg().c_str());
   }
}

void UIAdapter::render(const imba::Users u, ui::Transactions& txs)
{
   static const ImGuiTreeNodeFlags rootFlags = ImGuiTreeNodeFlags_DrawLinesToNodes
      | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Leaf |
      ImGuiTreeNodeFlags_FramePadding;
   bool searchInited = false;
   const auto nbTXs = txs.count();
   if (nbTXs) {
      ImGui::SameLine();
      ImGui::SetNextItemWidth(ImGui::GetTextLineHeightWithSpacing() * 23);
      if (ImGui::InputTextWithHint("##search txs", "search for TX or address", txs.searchBuf
         , sizeof(txs.searchBuf), ImGuiInputTextFlags_EnterReturnsTrue |
         ImGuiInputTextFlags_EscapeClearsAll)) {
         searchInited = true;
      }
      if (txs.searchBuf[0] == 0) { txs.found = 0; }
      if (txs.found) {
         ImGui::SameLine();
         ImGui::Text(": %u", txs.found);
      }
   }
   const bool rootExpanded = ImGui::TreeNodeEx(nbTXs ? std::format("total: {}", nbTXs)
      .c_str() : "loading...", rootFlags);
   if (nbTXs) {
      ImGui::SameLine(230);
      ImGui::Checkbox("Received", &txs.showReceived);
      ImGui::SameLine();
      ImGui::Checkbox("Sent", &txs.showSent);
      ImGui::SameLine();
      ImGui::Checkbox("*", &txs.expandAll);
      ImGui::SetItemTooltip("Expand all");
   }
   if (rootExpanded) {
      ImGui::BeginChild("ChildTXs", ImVec2(ImGui::GetContentRegionAvail().x
         , ImGui::GetContentRegionAvail().y));
      if (searchInited) {
         const std::string& searchStr{ txs.searchBuf };
         txs.found = 0;
         for (auto& tx : txs()) {
            tx.focusMe = false;
            if (searchStr.length() == 64) {
               if (tx.id == searchStr) {
                  tx.focusMe = true;
                  ++txs.found;
                  continue;
               }
               for (const auto& in : tx.dets.inputs) {
                  if (in.txId == searchStr) {
                     tx.focusMe = true;
                     ++txs.found;
                     break;
                  }
               }
            } else { //search for address
               bool addrFound = false;
               for (const auto& out : tx.outs) {
                  if (out.address == searchStr) {
                     tx.focusMe = true;
                     addrFound = true;
                     break;
                  }
               }
               if (!addrFound) {
                  for (const auto& out : tx.dets.outputs) {
                     if (out.address == searchStr) {
                        tx.focusMe = true;
                        addrFound = true;
                        break;
                     }
                  }
               }
               if (!addrFound) {
                  for (const auto& in : tx.dets.inputs) try {
                     const auto& extTX = txs.ext(in.txId);
                     for (const auto& out : extTX.dets.outputs) {
                        if (out.address == searchStr) {
                           tx.focusMe = true;
                           addrFound = true;
                           break;
                        }
                     }
                  } catch (const std::out_of_range&) {}
               }
               if (addrFound) { ++txs.found; }
            }
         }
         logger_->debug("[UI:txs:search] {}[{}] found: {}", searchStr
            , searchStr.length(), txs.found);
         //if (txs.found) { txs.searchBuf[0] = 0; }
      }
      int i = 0;
      for (auto& tx : txs()) {
         std::string cat{ "?" };
         switch (tx.cat) {
         case ui::Transaction::Category::receive:
            if (!txs.showReceived) { continue; }
            cat = "r";
            break;
         case ui::Transaction::Category::send:
            if (!txs.showSent) { continue; }
            cat = "s";
            break;
         case ui::Transaction::Category::cancelled:
            cat = "c";
            break;
         default: break;
         }
         ImGuiTreeNodeFlags txFlags = ImGuiTreeNodeFlags_DrawLinesFull |
            ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_FramePadding;
         if (txs.expandAll) {
            txFlags |= ImGuiTreeNodeFlags_DefaultOpen;
         }
         if (tx.focusMe) {
            txFlags |= ImGuiTreeNodeFlags_Selected;
            tx.expanded = true;
         }
         if (tx.expanded) {
            txFlags |= ImGuiTreeNodeFlags_DefaultOpen;
         }
         const auto txAmount = tx.amount + tx.fee;
         ImGui::PushID(i++);
         const bool txExpanded = ImGui::TreeNodeEx(tx.strTS.c_str(), txFlags);
         ImGui::SameLine();
         if (tx.cat == ui::Transaction::Category::cancelled) {
            ImGui::BeginDisabled();
         } else {
            if (txAmount > 0) {
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 1.0f, 0.8f, 1.0f));
            } else if (txAmount < 0) {
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.8f, 0.8f, 1.0f));
            }
         }
         ImGui::Text(std::format("{}{}", (txAmount >= 0) ? " " : "", convo::
            FixedDecimalValue(txAmount, 8).toString()).c_str());
         if (tx.cat == ui::Transaction::Category::cancelled) {
            ImGui::EndDisabled();
         } else if (txAmount != 0) {
            ImGui::PopStyleColor();
         }
         ImGui::SameLine();
         ImGui::Text(cat.c_str());
         ImGui::SameLine();
         if (tx.nbConf.load() && (tx.nbConf.load() < 100)) {
            ImGui::Text(std::format("conf#:{}", tx.nbConf.load()).c_str());
         } else {
            ImGui::BeginDisabled();
            ImGui::PushStyleColor(ImGuiCol_CheckMark, ImGui::GetStyle().Colors[ImGuiCol_Text]);
            ImGui::PushStyleColor(ImGuiCol_CheckboxSelectedBg, ImGui::GetStyle().Colors[ImGuiCol_WindowBg]);
            ImGui::Checkbox(std::format("##txc {}", i).c_str(), &tx.confirmed);
            ImGui::PopStyleColor(), ImGui::PopStyleColor();
            ImGui::EndDisabled();
         }
         ImGui::SameLine();
         ImGui::Text(tx.label.c_str());

         if (txExpanded) {
            double feePrinted = 0.0;
            for (const auto& out : tx.outs) {
               switch (out.cat) {
               case ui::Transaction::Category::receive:
                  if (!txs.showReceived) { continue; }
                  break;
               case ui::Transaction::Category::send:
                  if (!txs.showSent) { continue; }
                  break;
               default: break;
               }
               if (tx.outs.size() > 1) {
                  ImGui::PushStyleColor(ImGuiCol_Text, (out.amount < 0) ?
                     ImVec4(0.7f, 0.5f, 0.5f, 1.0f) : ImVec4(0.5f, 0.7f, 0.5f, 1.0f));
                  ImGui::Text(std::format("{}{}", (out.amount > 0) ? " " : ""
                     , convo::FixedDecimalValue(out.amount, 8).toString()).c_str());
                  ImGui::PopStyleColor();
                  ImGui::SameLine();
               }
               ImGui::BeginDisabled();
               ImGui::Text("->");
               ImGui::EndDisabled();
               ImGui::SameLine();
               ImGui::Text(out.address.c_str());
               if (out.cat == ui::Transaction::Category::send) {
                  ImGui::SameLine();
                  ImGui::BeginDisabled();
                  ImGui::Text("#");
                  ImGui::EndDisabled();
                  ImGui::SameLine();
                  ImGui::Text("%d", out.vout);
               }
               if (tx.fee && (feePrinted != tx.fee)) {
                  ImGui::SameLine();
                  ImGui::BeginDisabled();
                  ImGui::Text(" fee:");
                  ImGui::EndDisabled();
                  ImGui::SameLine();
                  ImGui::Text(convo::FixedDecimalValue(-tx.fee, 8).toString().c_str());
                  feePrinted = tx.fee;
               }
            }
            ImGuiTreeNodeFlags txDetFlags = ImGuiTreeNodeFlags_DrawLinesNone |
               ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
               ImGuiTreeNodeFlags_FramePadding;
            if (tx.focusMe && (tx.id == txs.searchBuf)) {
               txDetFlags |= ImGuiTreeNodeFlags_Selected;
            }
            const bool txDetExpanded = ImGui::TreeNodeEx(tx.id.c_str(), txDetFlags);
            ImGui::SameLine();
            if (ImGui::Button(std::format("Copy##ctx {}", i).c_str())) {
               ImGui::LogToClipboard();
               ImGui::LogText(tx.id.c_str());
               ImGui::LogFinish();
            }
            if (txDetExpanded) {
               if (tx.nbConf.load()) {
                  ImGui::BeginDisabled();
                  ImGui::Text("conf#:");
                  ImGui::EndDisabled();
                  ImGui::SameLine();
                  ImGui::Text("%u", tx.nbConf.load());
                  if (tx.dets.blockHeight) {
                     ImGui::SameLine();
                     ImGui::BeginDisabled();
                     ImGui::Text("block#:");
                     ImGui::EndDisabled();
                     ImGui::SameLine();
                     ImGui::Text("%u", tx.dets.blockHeight);
                     ImGui::SameLine();
                     ImGui::BeginDisabled();
                     ImGui::Text("#");
                     ImGui::EndDisabled();
                     ImGui::SameLine();
                     ImGui::Text("%d", tx.dets.blockIndex);
                     ImGui::SameLine();
                     ImGui::BeginDisabled();
                     ImGui::Text("@");
                     ImGui::EndDisabled();
                     ImGui::SameLine();
                     ImGui::Text(std::format("{:%Y-%m-%d %H:%M:%S}", std::chrono::floor
                        <std::chrono::seconds>(tx.dets.blockTime)).c_str());
                  }
               } else if (tx.cat != ui::Transaction::Category::cancelled) {
                  ImGui::Button(std::format("Bump fee (RBF)##rbf {}", tx.id).c_str());
                  ImGui::SameLine();
                  ImGui::Button(std::format("CPFP##cpfp {}", tx.id).c_str());
                  ImGui::SameLine();
                  ImGui::Button(std::format("Remove (pruned funds)##rm {}", tx.id).c_str());
               }
               if (!tx.dets.wtxid.empty()) {
                  ImGui::BeginDisabled();
                  ImGui::Text("wtxid:");
                  ImGui::EndDisabled();
                  ImGui::SameLine();
                  ImGui::Text(tx.dets.wtxid.c_str());
               }
               if (tx.dets.empty()) {
                  if (tx.dets.requested) {
                     ImGui::Text("loading...");
                  } else {
                     sendRequest(u, { {"tx_details", tx.id}});
                     tx.dets.requested = true;
                  }
               } else {
                  ImGui::BeginDisabled();
                  ImGui::Text("vsize:");
                  ImGui::EndDisabled();
                  ImGui::SameLine();
                  if (tx.dets.vsz == tx.dets.sz) {
                     ImGui::Text("%u", tx.dets.vsz);
                  } else {
                     ImGui::Text("%u (%u)", tx.dets.vsz, tx.dets.sz);
                  }
                  ImGui::SameLine();
                  ImGui::BeginDisabled();
                  ImGui::Text("weight:");
                  ImGui::EndDisabled();
                  ImGui::SameLine();
                  ImGui::Text("%u", tx.dets.weight);
                  if (tx.dets.locktime) {
                     ImGui::SameLine();
                     ImGui::BeginDisabled();
                     ImGui::Text("locktime:");
                     ImGui::EndDisabled();
                     ImGui::SameLine();
                     ImGui::Text("%u", tx.dets.locktime);
                  }
                  for (int n = 0; n < tx.dets.inputs.size(); ++n) {
                     const auto& in = tx.dets.inputs.at(n);
                     ImGuiTreeNodeFlags txInFlags = ImGuiTreeNodeFlags_DrawLinesNone |
                        ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                        ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_Bullet;
                     if (tx.focusMe && (in.txId == txs.searchBuf)) {
                        txInFlags |= ImGuiTreeNodeFlags_Selected;
                     }
                     if (ImGui::TreeNodeEx(std::format("< {} #{}", in.txId, in.vout)
                        .c_str(), txInFlags)) {
                        const auto txIdx = txs[in.txId];
                        if (txIdx < 0) try {
                           auto& extTX = txs.ext(in.txId);
                           if (in.vout < extTX.dets.outputs.size()) {
                              const auto& out = extTX.dets.outputs.at(in.vout);
                              ImGui::Text(convo::FixedDecimalValue(out.amount, 8).toString()
                                 .c_str());
                              ImGui::SameLine();
                              ImGui::Text(out.address.c_str());
                           }
                        } catch (const std::out_of_range&) {
                           ImGui::SameLine();
                           ImGui::Text("...");
                           sendRequest(u, { {"ext_tx_details", in.txId} });
                        } else {
                           ImGui::SameLine();
                           if (ImGui::Button("<*>")) {
                              auto& tx = txs[txIdx];
                              if (tx.focusMe) {
                                 tx.focusMe = false;
                                 tx.expanded = false;
                              } else {
                                 tx.focusMe = true;
                              }
                           }
                           ImGui::SetItemTooltip("go to corresponding TX");
                        }
                        ImGui::TreePop();
                     } else {
                        ImGui::SameLine();
                        if (ImGui::Button(std::format("Copy##cin {}/{}", i, n).c_str())) {
                           ImGui::LogToClipboard();
                           ImGui::LogText(in.txId.c_str());
                           ImGui::LogFinish();
                        }
                     }
                  }
                  for (const auto& out : tx.dets.outputs) {
                     ImGui::Text("   >"); ImGui::SameLine();
                     ImGui::Text(convo::FixedDecimalValue(out.amount, 8).toString()
                        .c_str());
                     ImGui::SameLine();
                     ImGui::Text(out.address.c_str());
                     if (!out.type.empty()) {
                        ImGui::SameLine();
                        ImGui::BeginDisabled();
                        ImGui::Text("type:");
                        ImGui::EndDisabled();
                        ImGui::SameLine();
                        ImGui::Text(out.type.c_str());
                     }
                  }
               }
               ImGui::TreePop();
            }
            ImGui::TreePop();
         } else {
            if (tx.expanded) { tx.expanded = false; }
         }
         ImGui::PopID();
      }
      ImGui::EndChild();
      ImGui::TreePop();
   }
}

void UIAdapter::render(const imba::Users u, ui::Widget& widget)
{
   const auto& status = widget.status();
   const auto& name = widget.name();
   const auto& title = status.empty() ? name : std::format("{} {}###{}", name
      , status, name);
   ImGuiWindowFlags flags = 0;
   if (widget.newEvent.load()) {
      flags |= ImGuiWindowFlags_UnsavedDocument;
   }
   if (ImGui::Begin(title.c_str(), nullptr, flags)) {
      //const float szRef = ImGui::GetTextLineHeightWithSpacing();
      if (ImGui::BeginTabBar((name + " TabBar").c_str())) {
         ImGuiTabItemFlags wltTabFlags = ImGuiTabItemFlags_None;
         if (widget.wallets.newEvent.load()) {
            wltTabFlags |= ImGuiTabItemFlags_UnsavedDocument;
         }
         if (ImGui::BeginTabItem("Wallets")) {
            render(u, widget.curBlock.load(), widget.wallets);
            ImGui::Separator();
            if (ImGui::Button(" + ")) {
               //new wallet action
            }
            ImGui::SetItemTooltip("Create new wallet");
            ImGui::SameLine();
            if (ImGui::Button("Import##import w")) {
               //import wallet action
            }
            ImGui::SameLine();
            if (ImGui::Button("Load##load w")) {
               //load wallet action
            }
            ImGui::EndTabItem();
            if (widget.wallets.newEvent.load()) {
               widget.wallets.newEvent = false;
               widget.newEvent = false;
            }
         }
         const bool noWallets = widget.wallets.empty();
         if (noWallets) {
            ImGui::BeginDisabled();
         }
         for (const auto& symbol : widget.config.symbols()) {
            if (ImGui::BeginTabItem(std::format("Send {}", symbol).c_str())) {
               renderOrder(u, widget, symbol);
               ImGui::EndTabItem();
            }
         }
         if (noWallets) {
            ImGui::EndDisabled();
         }
         ImGuiTabItemFlags txTabFlags = ImGuiTabItemFlags_None;
         if (widget.transactions.newEvent.load()) {
            txTabFlags |= ImGuiTabItemFlags_UnsavedDocument;
         }
         if (ImGui::BeginTabItem("Transactions", nullptr, txTabFlags)) {
            render(u, widget.transactions);
            ImGui::EndTabItem();
            if (widget.transactions.newEvent.load()) {
               widget.transactions.newEvent = false;
               widget.newEvent = false;
            }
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

SeqId UIAdapter::sendRequest(const imba::Users u, const json& msg)
{
   const auto& destUser = imba::User::create(u);
   const auto msgId = pushRequest(user_, destUser, msg.dump(), ContentType::json);
   if (dumpAPI_) {
      logger_->debug("[UI::sendRequest] #{} -> {}: {}", msgId, destUser->name()
         , Settings::dump(msg));
   }
   return msgId;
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
   timeBeginPeriod(1);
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
   timeEndPeriod(1);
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
UIAdapter::UIAdapter(const std::shared_ptr<spdlog::logger>& logger
   , const json& settings, HINSTANCE hInst, int nCmdShow)
   : convo::WorkerPool({ FrameWQ::create() }, 1, 1)
   , imba::Adapter(logger, imba::User::create(imba::Users::UI), settings)
{
   init(hInst, nCmdShow);
   readSettings();
}
#else
UIAdapter::UIAdapter(const std::shared_ptr<spdlog::logger>& logger
   , const json& settings)
   : imba::Adapter(logger, imba::User::create(imba::Users::UI), settings)
{
   init();
   readSettings();
}
#endif

UIAdapter::~UIAdapter()
{
   deinit();
}

void UIAdapter::readSettings()
{
   if (settings_.contains("fps") && settings_["fps"].is_boolean()) {
      showFPS_ = settings_["fps"].get<bool>();
   }
   if (settings_.contains("demo") && settings_["demo"].is_boolean()) {
      showDemo_ = settings_["demo"].get<bool>();
   }
}

template<typename T>
static void getField(T& tgt, const json& src, const std::string& key)
{
   if (src.contains(key)) {
      tgt = src[key].get<T>();
   }
}
static void fillTX(ui::Transaction& tx, const json& msg)
{
   getField(tx.dets.wtxid, msg, "wtxid");
   getField(tx.dets.vsz, msg, "vsize");
   getField(tx.dets.sz, msg, "size");
   getField(tx.dets.locktime, msg, "locktime");
   getField(tx.dets.weight, msg, "weight");
   for (const auto& msgIn : msg["inputs"]) {
      ui::Transaction::Details::Input in{};
      getField(in.txId, msgIn, "txid");
      getField(in.vout, msgIn, "vout");
      tx.dets.inputs.emplace_back(std::move(in));
   }
   for (const auto& msgOut : msg["outputs"]) {
      ui::Transaction::Details::Output out{};
      getField(out.address, msgOut, "address");
      getField(out.amount, msgOut, "amount");
      getField(out.type, msgOut, "type");
      tx.dets.outputs.emplace_back(std::move(out));
   }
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
      if (env.message.empty()) { return convo::ProcessingResult::Success; }
      if (env.message.find("block:") == 0) {
         const auto curBlock = std::stoul(env.message.substr(6));
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         widget.curBlock = curBlock;
         widget.transactions.incNbConf();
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
            const auto& label = msgAddr["label"].get<std::string>();
            if (!label.empty()) {
               std::memcpy(addr.label, label.data(), label.size() + 1);
            }
            addr.balance.txN = msgAddr["txN"].get<uint32_t>();
            sumTxN += addr.balance.txN.load();
            addr.balance.received = msgAddr["received"].get<int64_t>();
            addrList[msgAddr["id"].get<std::string>()] = std::move(addr);
         }
         const auto& walletId = msgAddrs["wallet_id"].get<std::string>();
         auto& wallet = widget.wallets[walletId];
         if (!wallet.addresses.empty() && !addrList.empty()) {
            widget.newEvent = true;
            widget.wallets.newEvent = true;
         }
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
            if (addr.contains("outpoints") && addr["outpoints"].is_array()) {
               address.outpoints.clear();
               for (const auto& outp : addr["outpoints"]) {
                  address.outpoints.push_back(ui::Address::Outpoint{ .txid =
                     outp["txid"].get<std::string>(), .vout = outp["vout"].get<int>()
                     , .amount = outp["amount"].get<double>()});
               }
            }
            if (address.address.empty()) {
               address.address = addrStr;
               if (addr.contains("label")) {
                  const auto& label = addr["label"].get<std::string>();
                  if (!label.empty()) {
                     std::memcpy(address.label, label.data(), label.size() + 1);
                  }
               }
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
      } else if (msg.contains("transactions")) {
         const auto& msgTXs = msg["transactions"];
         ui::Transactions::List txs;
         txs.reserve(msgTXs.size());
         auto& widget = getWidget(env.sender);
         widget.status.clear();
         for (const auto& tx : msgTXs) {
            auto nbConf = tx["confirmations"].get<uint32_t>();
            if (!nbConf) {
               widget.newEvent = true;
               widget.transactions.newEvent = true;
            }
            auto cat = ui::Transaction::Category::unknown;
            const auto& strCat = tx["category"].get<std::string>();
            if (strCat == "receive") { cat = ui::Transaction::Category::receive; }
            else if (strCat == "send") { cat = ui::Transaction::Category::send; }
            const auto& ts = std::chrono::system_clock::from_time_t(
               tx["time"].get<time_t>());
            const auto amount = tx["amount"].get<double>();

            ui::Transaction transaction;
            transaction.id = tx["txid"].get<std::string>();
            transaction.outs.push_back({ .cat = cat, .vout = tx["vout"].get<int>()
               , .address = tx["address"].get<std::string>(), .amount = amount });
            transaction.label = tx["label"].get<std::string>();
            if (tx.contains("blockheight")) {
               transaction.dets.blockHeight = tx["blockheight"].get<uint32_t>();
               transaction.dets.blockIndex = tx["blockindex"].get<int32_t>();
               transaction.dets.blockTime = std::chrono::system_clock::from_time_t(
                  tx["blocktime"].get<time_t>());
            } else {
               cat = ui::Transaction::Category::cancelled;
               nbConf = 0;
            }
            transaction.cat = cat; transaction.amount = amount;
            transaction.fee = tx.contains("fee") ? tx["fee"].get<double>() : 0.0;
            transaction.nbConf = nbConf; transaction.confirmed = (nbConf > 1);
            transaction.ts = ts; transaction.strTS = std::format("{:%Y-%m-%d %H:%M:%S}"
               , std::chrono::floor<std::chrono::seconds>(ts));
            const auto& wtxid = tx["wtxid"].get<std::string>();
            if (wtxid != transaction.id) { transaction.dets.wtxid = wtxid; }

            txs.emplace_back(std::move(transaction));
         }
         widget.transactions.insert(txs);
      } else if (msg.contains("is_addr_valid")) {
         const auto& msgAddrValid = msg["is_addr_valid"];
         const auto& address = msgAddrValid["address"].get<std::string>();
         const bool isValid = msgAddrValid["valid"].get<bool>();
         {
            std::lock_guard<std::mutex> lock(mtxReqs_);
            addrValid_[address] = isValid;
         }
         getWidget(env.sender).order.stopAddressValidation(address, isValid);
      } else if (msg.contains("estimate_fee")) {
         const auto& msgEstFee = msg["estimate_fee"];
         auto& widget = getWidget(env.sender);
         widget.order.feeEstInProgress = false;
         if (msgEstFee.contains("fee")) {
            widget.order.fee = msgEstFee["fee"].get<double>();
         }
         if (msgEstFee.contains("vsize")) {
            widget.order.vsize = msgEstFee["vsize"].get<uint32_t>();
            widget.order.feePerByte = widget.order.fee * 100000000.0 / widget.order.vsize;
         }
         if (msgEstFee.contains("fpb")) {
            widget.order.feePerByte = msgEstFee["fpb"].get<double>();
         }
      } else if (msg.contains("tx_details")) {
         const auto& msgTxDet = msg["tx_details"];
         auto& widget = getWidget(env.sender);
         int txIdx = widget.transactions[msgTxDet["txid"].get<std::string>()];
         if (txIdx < 0) { return convo::ProcessingResult::Error; }
         widget.status.clear();
         auto& tx = widget.transactions[txIdx];
         std::lock_guard<std::mutex> lock(widget.transactions.mtx());
         fillTX(tx, msgTxDet);
         tx.dets.requested = false;
      } else if (msg.contains("ext_tx_details")) {
         const auto& msgTxDet = msg["ext_tx_details"];
         ui::Transaction tx{};
         tx.id = msgTxDet["txid"].get<std::string>();
         fillTX(tx, msgTxDet);
         getWidget(env.sender).transactions.ext({ tx });
      } else {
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

   beginFrame();
   auto& io = ImGui::GetIO();

   if (showDemo_) {
      ImGui::ShowDemoWindow();
   }
   if (showFPS_) {
      ImGui::SetNextWindowBgAlpha(0.35f);
      if (ImGui::Begin("Frame rate")) {
         ImGui::Text("avg %.3f ms/frame = %.1f fps", 1000.0f / io.Framerate
            , io.Framerate);
      }
      ImGui::End();
   }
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
#ifdef WIN32
      Sleep((DWORD)((ui::usFrameTime - frameProc).count() / 1000));
#else
      std::this_thread::sleep_for(ui::usFrameTime - frameProc);
#endif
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

std::pair<bool, bool> UIAdapter::isAddressValid(const imba::Users u, const char* addr)
{
   if (addr[0] == 0) { return { false, false }; }
   const std::string strAddr{ addr };
   if (strAddr.length() < 23) { return { false, false }; }
   std::lock_guard<std::mutex> lock(mtxReqs_);
   const auto& itValid = addrValid_.find(strAddr);
   if (itValid == addrValid_.end()) {
      sendRequest(u, { {"is_addr_valid", strAddr} });
      addrValid_[strAddr] = false;
      return { false, true };
   } else {
      return { itValid->second, false };
   }
}
