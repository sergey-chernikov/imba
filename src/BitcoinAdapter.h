#ifndef __IMBA_BITCOIN_ADAPTER_H__
#define __IMBA_BITCOIN_ADAPTER_H__

#include <unordered_set>
#include "WorkQueue/Worker.h"
#include "Address.h"
#include "CommonAdapter.h"
#include "RPC/Bitcoin.h"


namespace spdlog {
   class logger;
}

namespace imba {
   class BitcoinAdapter : public imba::Adapter, public convo::WorkerPool
   {
   public:
      BitcoinAdapter(const std::shared_ptr<spdlog::logger>&
         , const nlohmann::json& settings, bool dumpRPC);
      ~BitcoinAdapter() noexcept override;

      std::string name() const override { return "Bitcoin"; }

      convo::ProcessingResult process(const convo::msg::Envelope&) override final;

   protected:
      std::shared_ptr<convo::Worker> worker(const std::shared_ptr<convo::InData>&) override;

#if 0
      convo::ProcessingResult processRecoverTransactions(const cs::mon::Request::RecoverTransactions::Reader&
         , const std::string& replyQ, const std::string& corrId) override;
      convo::ProcessingResult processWithdrawFeeEst(const cs::mon::Request::GetWithdrawalFeeEstimate::Reader&
         , const std::string& replyQ, const std::string& corrId) override;
#endif
   private:
      bool start() override;

      using ResponseRPC = std::function<void(const nlohmann::json&)>;
      void requestRPC(const convo::RPC::BitcoinRPC& req, const ResponseRPC&);
      nlohmann::json getRPCresponse(const convo::RPC::BitcoinRPC&);

      void getCurBlock(const std::function<void(uint32_t)>&, bool force = false);
      void checkWalletsBalance();
#if 0
      void startMonitorAddress(const std::string&, unsigned pollIntervalS) override;
      void startMonitorTX(const std::string&, unsigned pollIntervalS) override;
      cs::mon::HealthStatus healthy() const override;
#endif
      void registerUsedAddresses();
      void processPasswordPrompt(convo::msg::SeqId reqId, const std::string& cbId
         , uint32_t cnt);
      void presentPubKey(convo::msg::SeqId reqId, const std::string& pubKey
         , uint32_t cnt);

      struct Transaction
      {
         std::string destAddress;
         uint64_t    amount;
         std::function<void(const std::string&)>   fnCleanUp{ nullptr };
         std::string signId{};
         std::string txId{};
         std::string walletId{};
         std::string changeAddr{};
         uint64_t    changeAmount{ 0 };
         uint64_t    totalInput{ 0 };
         uint64_t    fee{ 2300 };
         float       feePerByte{ 3.0 };
         int   nbSpenders{ 0 };
         int   nbRecipients{ 0 };
         std::string failedReason{};
         std::string fundedHex{};

         ~Transaction()
         {
            if (!signId.empty() && fnCleanUp) {
               fnCleanUp(signId);
            }
         }
      };
      using TransactionCb = std::function<void(const std::shared_ptr<Transaction>&)>;
      void mkWithdrawTX(const std::string& recvAddr, uint64_t amount, const TransactionCb&);

      struct TxDetail
      {
         std::string txHash;
         convo::FixedDecimalValue   amount;
         int32_t  confCount{ 0 };
      };
      using TransactionsCb = std::function<void(const std::vector<TxDetail>&
         , const std::string& errMsg, bool retry)>;
      void getAddressTXs(const std::string& address, const TransactionsCb&
         , uint32_t minConf = 0, uint32_t maxConf = 9999999);
      convo::ProcessingResult processAddrBalance(const std::string& address);
      convo::ProcessingResult processSendTX(const std::string& walletPass);
      convo::ProcessingResult processValidateAddr(const std::string&);
      convo::ProcessingResult processWalletBalance(const std::string& walletId);

      void listWallets();

      struct Balance
      {
         int64_t trusted{ 0 };
         int64_t pending{ 0 };
         int64_t immature{ 0 };
         int64_t used{ 0 };

         bool operator==(const Balance& bal) const
         {
            return ((trusted == bal.trusted) && (pending == bal.pending) &&
               (immature == bal.immature) && (used == bal.used));
         }
         bool operator!=(const Balance& bal) const
         {
            return !operator==(bal);
         }
      };
      static Balance getWalletBalance(const nlohmann::json& mine);

   private:
      const std::shared_ptr<convo::msg::User>   uiUser_;
      convo::HostPort   rpcEndpoint_;
      std::string       rpcUser_, rpcPassword_;
      uint32_t    curBlock_{ 0 };

      struct TX {
         uint32_t height;
         int64_t  value;
      };
      std::unordered_map<std::string, TX> pendingZCs_;

      struct AddrBalance : public Balance
      {
         uint32_t txN{ 0 };
         std::string id{};
         bool  isNew{ true };
      };

      std::unordered_map<std::string, Balance>     wallets_;
      std::unordered_map<std::string, AddrBalance> addresses_;
      int   lastAddrIndex_{ 0 };
#if 0
      std::unordered_set<std::string>          refreshIds_;
      std::map<convo::msg::SeqId, BinaryData>  broadcastReqs_;
      std::map<BinaryData, std::map<Address, uint64_t>> zcCache_;
      std::unordered_map<std::string, std::string> ledgerIdByAddr_;
#endif
   };
}

#endif // __BITCOIN_ADAPTER_H__
