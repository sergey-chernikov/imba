#include "BitcoinAdapter.h"
#include <future>
#include <random>
#include <spdlog/spdlog.h>
#include "ProtoUtils.h"
#include "Settings.h"
#include "Signer/CoinSelection.h"
#include "Signer/ResolverFeed_Wallets.h"
#include "Signer/ScriptSpender.h"
#include "base/StringUtils.h"
#include "base/SystemFileUtils.h"
#include "Wallets/GetPassphrase.h"
#include "Wallets/IOHeader.h"
#include "Wallets/Seeds/Seeds.h"

using json = nlohmann::json;
using namespace convo;
using namespace imba;
using namespace Armory;

namespace {
   static const int64_t kMult = 100000000;
}

BitcoinAdapter::BitcoinAdapter(const std::shared_ptr<spdlog::logger>& logger
   , const json& settings, bool dumpRPC)
   : imba::Adapter(logger, imba::User::create(imba::Users::Bitcoin), settings, dumpRPC)
   , uiUser_(imba::User::create(imba::Users::UI))
{
   if (settings_.contains("rpc") && settings_["rpc"].is_object()) {
      const auto& rpc = settings_["rpc"];
      rpcEndpoint_.host = rpc["host"].get<std::string>();
      rpcEndpoint_.port = rpc["port"].get<std::string>();
      if (rpc.contains("user")) {
         rpcUser_ = rpc["user"].get<std::string>();
      }
      if (rpc.contains("password")) {
         rpcPassword_ = rpc["password"].get<std::string>();
      }
   }
}

BitcoinAdapter::~BitcoinAdapter() noexcept = default;

void BitcoinAdapter::listWallets()
{
   requestRPC(convo::RPC::Bitcoin::ListWallets(rpcEndpoint_), [this]
      (const json& res)
   {
      static const std::chrono::seconds pollInt{ 15 };
      const auto& now = msg::bus_clock::now();
      if (res.is_null()) {
         pushUpdate(user_, uiUser_, "status:no connection");
         pushRequest(user_, user_, "list_wallets", msg::ContentType::text
            , now + pollInt * 2);
         return;
      }
      pushRequest(user_, user_, "get_cur_block", msg::ContentType::text
         , now + pollInt, 0, pollInt);

      if (res.contains("result") && res["error"].is_null()) {
         auto wallets = json::array({});
         for (const auto& wallet : res["result"]) {
            const auto& walletName = wallet.get<std::string>();
            wallets_[walletName] = {};
            wallets.push_back(walletName);
         }
         pushUpdate(user_, uiUser_, json{ {"wallets", wallets}}.dump()
            , msg::ContentType::json);
      }
      else {
         pushUpdate(user_, uiUser_, "status:" + res["error"].get<std::string>());
      }
   });
}

bool BitcoinAdapter::start()
{
   pushUpdate(user_, uiUser_, "start:" + settings_["network"].get<std::string>());
   pushRequest(user_, user_, "list_wallets");
   pushRequest(user_, user_, "get_cur_block");

   return imba::Adapter::start();
}

ProcessingResult BitcoinAdapter::process(const msg::Envelope &env)
{
   if (env.contentType == msg::ContentType::capnp) {
#if 0
      if (env.isRequest()) {
         return imba::Adapter::process(env);
      }
#endif
   }
   else if (env.contentType == msg::ContentType::text) {
      if (env.message == "list_wallets") {
         listWallets();
         return ProcessingResult::Success;
      }
      else if (env.message.find("monitor_address:") == 0) {
         const auto& address = env.message.substr(16);
         //if (monAddr_.find(address) != monAddr_.end()) {
            pushRequest(user_, user_, "monitor_address:" + address
               , msg::ContentType::text, msg::bus_clock::now() +
               env.repeatInterval, 0, env.repeatInterval);
         //}
         getAddressTXs(address, [this, address, env](const std::vector<TxDetail>& txs
            , const std::string& errMsg, bool retry)
         {
            if (retry) {
               if (env.repeatInterval.count()) {
                  pushRequest(user_, user_, env.message, msg::ContentType::text
                     , msg::bus_clock::now() + env.repeatInterval, 0, env.repeatInterval);
               }
               return;
            }
            capnp::MallocMessageBuilder msg;
#if 0
            auto notif = msg.initRoot<cs::Notification>();
            if (!errMsg.empty()) {
               logger_->error("[{}::monitor_address] invalid result: {}", name(), errMsg);
               notif.setError(errMsg);
               return sendNotif(msg, makeDumpFnRPC("monitor_address", notif));
            }
            auto msgDepo = notif.initDeposit();
            auto msgAddr = msgDepo.initAddress();
            msgAddr.setAddress(address);
            auto msgAsset = msgAddr.initAsset();

            for (const auto& tx : txs) {
               auto msgTX = msgDepo.initTx();
               auto msgAmount = msgTX.initAmount();
               msgAmount.setAmount(tx.amount.toString());
               msgTX.setTxHash(tx.txHash);
               msgTX.setConfCount(tx.confCount);
               sendNotif(msg, makeDumpFnRPC("monitor_address", notif));
            }
#endif
         });
         return ProcessingResult::Success;
      }
      else if (env.message.find("monitor_tx:") == 0) {
         const auto& txId = env.message.substr(11);
         //if (env.repeatInterval.count() && (monTX_.find(txId) != monTX_.end())) {
            pushRequest(user_, user_, env.message, msg::ContentType::text
               , msg::bus_clock::now() + env.repeatInterval, 0, env.repeatInterval);
         //}
         const std::string wallet;  //FIXME
         requestRPC(convo::RPC::Bitcoin::GetTransaction(rpcEndpoint_, wallet
            , txId, false), [this, env, txId](const json& response)
         {
            if (response.is_null()) {
               if (env.repeatInterval.count()) {
                  pushRequest(user_, user_, env.message, msg::ContentType::text
                     , msg::bus_clock::now() + env.repeatInterval, 0, env.repeatInterval);
               }
               return;
            }
            capnp::MallocMessageBuilder msg;
#if 0
            auto notif = msg.initRoot<cs::Notification>();
            auto msgTX = notif.initTx();
            msgTX.setTxHash(txId);
            const auto& result = response["result"];
            auto msgAmount = msgTX.initAmount();
            msgAmount.setAmount(XBTDecimalAmount::fromArithmetic(result["amount"].get<double>()).toString());

            if (result.contains("confirmations")) {
               msgTX.setConfCount(result["confirmations"].get<int32_t>());
            } else {
               msgTX.setConfCount(0);
            }
            sendNotif(msg, makeDumpFnRPC("monitor_tx", notif));
#endif
         });
      }
      else if (env.message == "get_cur_block") {
         getCurBlock([this](uint32_t curBlock)
         {
            if (!curBlock) {
               pushUpdate(user_, uiUser_, "status:connection lost");
            }
            else {
               pushUpdate(user_, uiUser_, "block:" + std::to_string(curBlock));
               checkWalletsBalance();
            }
         }, true);
         if (env.repeatInterval.count()) {
            pushRequest(user_, user_, env.message, msg::ContentType::text
               , msg::bus_clock::now() + env.repeatInterval, 0, env.repeatInterval);
         }
         return ProcessingResult::Success;
      }
      else {
         if (env.isRequest()) {
            logger_->error("[{}::process] unknown request {}", name(), env.message);
         }
         else if (env.message.empty()) {
            return ProcessingResult::Success;
         }
      }
   }
   return ProcessingResult::Ignored;
}

std::shared_ptr<convo::Worker> imba::BitcoinAdapter::worker(const std::shared_ptr<convo::InData>&)
{
   return std::make_shared<convo::WorkerImpl>(convo::WorkerImpl::Handlers{
         std::make_shared<convo::HttpPostHandler>(logger_, convo::MTLSsettings{}, dumpAPI_
            , convo::ProxySettings{}, convo::HttpBasicAuth{ rpcUser_, rpcPassword_ })
      });
}

void BitcoinAdapter::getAddressTXs(const std::string& address, const TransactionsCb& cb
   , uint32_t minConf, uint32_t maxConf)
{
   const std::string wallet;  //FIXME
   requestRPC(convo::RPC::Bitcoin::ListUnspent(rpcEndpoint_, wallet, { address }
      , minConf, maxConf), [this, cb](const json& response)
   {
      if (response.is_null()) {
         return cb({}, "RPC connection error", true);
      }
      if (response.contains("result") && !response["result"].is_null() &&
         response["error"].is_null()) {
         std::vector<TxDetail> result;
         for (const auto& res : response["result"]) {
            TxDetail tx;
            tx.confCount = res.contains("confirmations") ? res["confirmations"]
               .get<int32_t>() : 0;
            tx.amount = convo::FixedDecimalValue(res["amount"].get<double>(), 8);
            tx.txHash = res["txid"].get<std::string>();
            result.emplace_back(std::move(tx));
         }
         cb(result, {}, false);
      } else {
         cb({}, response["error"]["message"].get<std::string>(), false);
      }
   });
}

#if 0
ProcessingResult BitcoinAdapter::processRecoverTransactions(const cs::mon::Request::RecoverTransactions::Reader& req
   , const std::string& replyQ, const std::string& corrId)
{
   const std::string address = req.getAddress().getAddress();
   getAddressTXs(address, [this, replyQ, corrId, blkRange = req.getBlockRange()
      , address, asset = req.getAddress().getAsset()]
      (const std::vector<TxDetail>& txs, const std::string& errMsg, bool retry)
   {
      capnp::MallocMessageBuilder msg;
      auto msgRep = msg.initRoot<cs::mon::Response>();
      msgRep.setSuccess(errMsg.empty());
      if (!errMsg.empty()) {
         msgRep.setError(errMsg);
         return sendResponse(replyQ, msg, corrId, makeDumpFnRPC("recoverTXs"
            , msgRep, replyQ, corrId));
      }
      auto msgTxRecover = msgRep.initRecoverTransactions();
      auto msgAddr = msgTxRecover.initAddress();
      msgAddr.setAddress(address);
      msgAddr.setAsset(asset);
      msgTxRecover.setBlockRange(blkRange);
      msgTxRecover.setTotalFound(txs.size());
      auto msgTXs = msgTxRecover.initTransactions(txs.size());
      for (int i = 0; i < txs.size(); ++i) {
         auto msgTX = msgTXs[i];
         const auto& tx = txs.at(i);
         msgTX.setAmount(tx.amount.toString());
         msgTX.setTxHash(tx.txHash);
         msgTX.setCoin(Coin::BTC);
         msgTX.setConfCount(tx.confCount);
         msgTX.setBlockNumber(curBlock() - tx.confCount);
      }
      sendResponse(replyQ, msg, corrId, makeDumpFnRPC("recoverTXs", msgRep
         , replyQ, corrId));
   }, req.getBlockRange().getEndBlock() - curBlock(), curBlock() - req
      .getBlockRange().getStartBlock());
   return ProcessingResult::Success;
}

ProcessingResult BitcoinAdapter::processWithdrawFeeEst(const cs::mon::Request::GetWithdrawalFeeEstimate::Reader& req
   , const std::string& replyQ, const std::string& corrId)
{
   mkWithdrawTX(bs::Address::fromAddressString(req.getToAddress())
      , std::stod(std::string{ req.getAmount() }) * 1e8
      , [this, replyQ, corrId](const std::shared_ptr<Transaction>& tx)
   {
      capnp::MallocMessageBuilder msg;
      auto msgRep = msg.initRoot<cs::mon::Response>();
      auto feeRep = msgRep.initWithdrawalFeeEstimate();
      msgRep.setSuccess(tx->failedReason.empty());
      if (!tx->failedReason.empty()) {
         msgRep.setError(tx->failedReason);
      }
      if (tx->feePerByte > 0) {
         feeRep.setBaseFee(XBTDecimalAmount::fromArithmetic(tx->feePerByte).toString());
      }
      feeRep.setEstimatedFee(XBTDecimalAmount::fromRawValue((int64_t)tx->fee).toString());
      feeRep.setCoin(Coin::BTC);
      sendResponse(replyQ, msg, corrId);
   });
   return ProcessingResult::Success;
}
#endif

void BitcoinAdapter::getCurBlock(const std::function<void(uint32_t)>& cb, bool force)
{
   if (!force && curBlock_) {
      return cb(curBlock_);
   }
   requestRPC(convo::RPC::Bitcoin::GetBlockCount(rpcEndpoint_), [this, cb]
      (const json& response)
   {
      if (response.contains("result") && response["error"].is_null()) {
         const auto blockNo = response["result"].get<uint32_t>();
         if (blockNo > curBlock_) {
            curBlock_ = blockNo;
            cb(blockNo);
         }
      }
      else {
         cb(0);
      }
   });
}

void BitcoinAdapter::requestRPC(const convo::RPC::BitcoinRPC& req, const ResponseRPC& cb)
{
   processQueued(req.mkRequest(), [this, cb](const std::shared_ptr<convo::OutData>& out)
   {
      const auto& data = std::static_pointer_cast<convo::HttpOut>(out);
      //healthy_ = (data != nullptr);
      if (!data) {
         cb({});
         return ProcessingResult::Error;
      }
      try {
         cb(json::parse(data->response));
         return ProcessingResult::Success;
      } catch (const json::exception&) {
         cb({});
         return ProcessingResult::Error;
      }
   });
}

json BitcoinAdapter::getRPCresponse(const convo::RPC::BitcoinRPC& req)
{
   auto prom = std::make_shared<std::promise<json>>();
   auto fut = prom->get_future();
   requestRPC(req, [prom, this, req](const json& resp)
   {
      if (dumpAPI_) {
         logger_->debug("[{}::{}] {}", name(), req.method(), resp.dump());
      }
      prom->set_value(resp);
   });
   if (fut.wait_for(std::chrono::milliseconds{ 237 }) == std::future_status::ready) {
      const std::string response = fut.get();
      return response;
   } else {
      logger_->error("[{}::getRPCresponse] {} timeout", name(), req.method());
      return {};
   }
}
#if 0
cs::mon::HealthStatus BitcoinAdapter::healthy() const
{
   if (useArmory_) {
      return static_cast<cs::mon::HealthStatus>((int)healthy_.load() + (int)!hotWallets_.empty());
   }
   else {
      return CryptoAdapter::healthy();
   }
}
#endif
#if 0
void BitcoinAdapter::startMonitorTX(const std::string& txId, unsigned pollIntervalS)
{
   if (pendingZCs_.find(txId) != pendingZCs_.end()) {
      const auto& tx = pendingZCs_[txId];
      capnp::MallocMessageBuilder msg;
      auto notif = msg.initRoot<cs::Notification>();
      auto msgTX = notif.initTx();
      msgTX.setTxHash(txId);
      auto msgAmount = msgTX.initAmount();
      msgAmount.setAmount(XBTDecimalAmount::fromRawValue(tx.value).toString());
      msgTX.setConfCount(0);
      sendNotif(msg, makeDumpFnRPC("monitor_tx", notif));
      pendingZCs_.erase(txId);
   }
   else {
      pushRequest(user_, user_, "monitor_tx:" + txId);
   }
   monEvtTX_.insert(txId);
}
#endif
#if 0
ProcessingResult BitcoinAdapter::processNewDepositAddr(const CryptoAsset::Reader& asset
   , const RPCmeta& meta)
{
   capnp::MallocMessageBuilder msg;
   auto rep = msg.initRoot<cs::Response>();
   rep.setSuccess(false);
   if (asset.getNetwork() != ::Network::BITCOIN) {
      rep.setError("invalid asset network");
      sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("newDepoAddr"
         , rep, meta.replyTo, meta.correlationId));
      return ProcessingResult::Error;
   }
   if (useArmory_) {
      if (healthy() != cs::mon::HealthStatus::FULLY_HEALTHY) {
         rep.setError("wallet not ready, yet");
         sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("newDepoAddr"
            , rep, meta.replyTo, meta.correlationId));
         return ProcessingResult::Error;
      }
      capnp::MallocMessageBuilder msgAB;
      auto msgWallet = msgAB.initRoot<Codec::Bridge::ToBridge>().initWallet();
      const auto& firstWallet = *hotWallets_.cbegin();
      msgWallet.setWalletId(firstWallet.first);
      msgWallet.setAccountId(firstWallet.second.accountId);
      auto msgGetAddr = msgWallet.initGetAddress();
      msgGetAddr.setNew();
      msgGetAddr.setType((uint32_t)AddressEntryType::P2WPKH);
      sendABrequest(msgAB, [this, meta, walletId=firstWallet.first]
         (const Codec::Bridge::RpcReply::Reader& response)
      {
         capnp::MallocMessageBuilder msg;
         auto rep = msg.initRoot<cs::Response>();
         rep.setSuccess(false);
         if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
            (response.getWallet().which() != Codec::Bridge::WalletReply::GET_ADDRESS)) {
            const std::string errMsg = response.getError();
            logger_->error("[{}::newDepoAddr] unexpected response {}: {}"
               , name(), (int)response.which(), errMsg);
            rep.setError(errMsg);
            sendResponse(meta.replyTo, msg, meta.correlationId
               , makeDumpFnRPC("newDepoAddr", rep, meta.replyTo, meta.correlationId));
            return ProcessingResult::Error;
         }
         rep.setSuccess(true);
         const auto& msgAddr = response.getWallet().getGetAddress();
         const auto& addr = bs::Address::fromAddressString(msgAddr.getAddressString());
         hotWallets_[walletId].depoAddresses[addr] = {};
         auto msgRep = rep.initGetNewDepositAddress();
         msgRep.setAddress(msgAddr.getAddressString());
         auto msgAsset = msgRep.initAsset();
         msgAsset.setCoin(Coin::BTC);
         msgAsset.setFormat(Format::UTXO);
         msgAsset.setNetwork(::Network::BITCOIN);
         sendResponse(meta.replyTo, msg, meta.correlationId
            , makeDumpFnRPC("newDepoAddr", rep, meta.replyTo, meta.correlationId));
         return ProcessingResult::Success;
      });
   }
   else {
      requestRPC(bs::Bitcoin::NewAddress(rpcEndpoint_, rpcWallet()), [this, meta]
         (const json& res)
      {
         capnp::MallocMessageBuilder msg;
         auto rep = msg.initRoot<cs::Response>();
         rep.setSuccess(false);
         if (res.is_null()) {
            logger_->error("[{}::newDepoAddr] no response", name());
            rep.setError("invalid response");
            return sendResponse(meta.replyTo, msg, meta.correlationId
               , makeDumpFnRPC("newDepoAddr", rep, meta.replyTo, meta.correlationId));
         }
         if (res.contains("result") && !res["result"].is_null() && res["error"].is_null()) {
            rep.setSuccess(true);
            auto msgRep = rep.initGetNewDepositAddress();
            msgRep.setAddress(res["result"].get<std::string>());
            auto msgAsset = msgRep.initAsset();
            msgAsset.setCoin(Coin::BTC);
            msgAsset.setFormat(Format::UTXO);
            msgAsset.setNetwork(::Network::BITCOIN);
            sendResponse(meta.replyTo, msg, meta.correlationId
               , makeDumpFnRPC("newDepoAddr", rep, meta.replyTo, meta.correlationId));
         } else {
            const auto& errMsg = res["error"]["message"].get<std::string>();
            logger_->error("[{}::newDepoAddr] invalid result: {}", name(), errMsg);
            rep.setError(errMsg);
            sendResponse(meta.replyTo, msg, meta.correlationId
               , makeDumpFnRPC("newDepoAddr", rep, meta.replyTo, meta.correlationId));
         }
      });
   }
   return ProcessingResult::Success;
}
#endif
ProcessingResult BitcoinAdapter::processAddrBalance(const std::string& address)
{
#if 0
   const auto& failedResponse = [this, meta](const std::string& errMsg)
   {
      capnp::MallocMessageBuilder msg;
      auto rep = msg.initRoot<cs::Response>();
      rep.setSuccess(false);
      rep.setError(errMsg);
      sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("addrBalance"
         , rep, meta.replyTo, meta.correlationId));
      return ProcessingResult::Error;
   };
#endif
   getAddressTXs(address, [this, address](const std::vector<TxDetail>& txs
      , const std::string& errMsg, bool retry)
   {
      capnp::MallocMessageBuilder msg;
#if 0
      auto rep = msg.initRoot<cs::Response>();
      rep.setSuccess(errMsg.empty());
      if (!errMsg.empty()) {
         rep.setError(errMsg);
         return sendResponse(meta.replyTo, msg, meta.correlationId
            , makeDumpFnRPC("addrBalance", rep, meta.replyTo, meta.correlationId));
      }
      auto msgRep = rep.initGetAddressBalance();
      auto msgAddr = msgRep.initAddress();
      msgAddr.setAddress(address);
      auto msgAsset = msgAddr.initAsset();

      XBTDecimalAmount balance{};
      for (const auto& tx : txs) {
         balance += tx.amount;
      }
      auto msgAmount = msgRep.initBalance(1)[0];
      msgAmount.setAmount(balance.toString());

      auto msgTXs = msgRep.initTxs(txs.size());
      for (int i = 0; i < txs.size(); ++i) {
         const auto& tx = txs.at(i);
         auto msgTX = msgTXs[i];
         msgTX.setTxHash(tx.txHash);
         auto msgAmount = msgTX.initAmount();
         msgAmount.setAmount(tx.amount.toString());
         msgAmount.setCoin(Coin::BTC);
         msgTX.setConfCount(tx.confCount);
      }
      sendResponse(meta.replyTo, msg, meta.correlationId
         , makeDumpFnRPC("addrBalance", rep, meta.replyTo, meta.correlationId));
#endif
   });
   return ProcessingResult::Success;
}

void BitcoinAdapter::mkWithdrawTX(const std::string& recvAddr, uint64_t amount
   , const TransactionCb& cb)
{
   const std::string wallet;  //FIXME
   auto tx = std::make_shared<Transaction>(Transaction{ recvAddr, amount });
   const json txOuts = json::array({ {{recvAddr, (double)(amount / 1e8)}} });
   requestRPC(convo::RPC::Bitcoin::CreateRawTransaction(rpcEndpoint_, wallet, txOuts)
      , [this, cb, tx, wallet](const json& response)
   {
      std::string txRaw;
      if (response.contains("result") && !response["result"].is_null() &&
         response["error"].is_null()) {
         txRaw = response["result"].get<std::string>();
      } else {
         logger_->error("[{}::withdraw] invalid create response: {}", name()
            , response.dump());
         tx->failedReason = response["error"]["message"].get<std::string>();
         return cb(tx);
      }

      requestRPC(convo::RPC::Bitcoin::FundRawTransaction(rpcEndpoint_, wallet, txRaw)
         , [this, cb, tx](const json& response)
      {
         if (response.contains("result") && !response["result"].is_null() &&
            response["error"].is_null()) {
            tx->fundedHex = response["result"]["hex"].get<std::string>();
            tx->fee = (uint64_t)(response["result"]["fee"].get<double>() * 1e8);
            tx->feePerByte = 0;
         } else {
            logger_->error("[{}::withdraw] invalid fund response: {}", name(), response.dump());
            tx->failedReason = response["error"]["message"].get<std::string>();
         }
         cb(tx);
      });
   });
}

ProcessingResult BitcoinAdapter::processSendTX(const std::string& walletPass /*TODO: put TX struct*/)
{
   const auto& failedResponse = [this](const std::string& errMsg
      , bool canRecover = false)
   {
      capnp::MallocMessageBuilder msg;
#if 0
      auto msgResp = msg.initRoot<cs::Response>();
      msgResp.setSuccess(false);
      msgResp.setError(errMsg);
      auto msgW = msgResp.initWithdraw();
      msgW.setCanRecover(canRecover);
      sendResponse(meta.replyTo, msg, meta.correlationId
         , makeDumpFnRPC("sendTX", msgResp, meta.replyTo, meta.correlationId));
#endif
      return ProcessingResult::Error;
   };
   std::string destAddr;
#if 0
   const std::string addrStr = req.getAddress().getAddress();
   try {
      destAddr = bs::Address::fromAddressString(addrStr);
   }
   catch (const std::exception& e) {
      return failedResponse(fmt::format("invalid dest address {}: {}", addrStr
         , e.what()), true);
   }
#endif
   const double amount = 0.0001; //FIXME
   const std::string wallet;
   mkWithdrawTX(destAddr, (uint64_t)(amount * 1e8), [this, walletPass
      , failedResponse, wallet](const std::shared_ptr<Transaction>& tx)
   {
      if (!tx->failedReason.empty()) {
         return failedResponse(tx->failedReason);
      }
      const auto& signAndSendTX = [this, failedResponse](const json& response)
      {
         std::string txSigned;
         if (response.contains("result") && !response["result"].is_null()
            && response["error"].is_null()) {
            txSigned = response["result"]["hex"].get<std::string>();
            if (response["result"].contains("errors")) {
               logger_->error("[{}::withdraw] sign errors: {}", name()
                  , response["result"]["errors"].dump());
            }
            if (response["result"].contains("warning")) {
               logger_->warn("[{}::withdraw] sign warning: {}", name()
                  , response["result"]["warning"].get<std::string>());
            }
         } else {
            logger_->error("[{}::withdraw] failed to sign: {}", name(), response.dump());
            return failedResponse(response["error"]["message"].get<std::string>());
         }

         requestRPC(convo::RPC::Bitcoin::SendRawTransaction(rpcEndpoint_, txSigned)
            , [this, failedResponse](const json& response)
         {
            std::string txHash;
            if (response.contains("result") && response["error"].is_null()) {
               txHash = response["result"].get<std::string>();
            } else {
               return failedResponse(response["error"]["message"].get<std::string>());
            }
            capnp::MallocMessageBuilder msg;
#if 0
            auto msgResp = msg.initRoot<cs::Response>();
            msgResp.setSuccess(true);
            auto msgWithdraw = msgResp.initWithdraw().initTxId();
            msgWithdraw.setTxHash(txHash);

            sendResponse(meta.replyTo, msg, meta.correlationId
               , makeDumpFnRPC("withdraw", msgResp, meta.replyTo, meta.correlationId));
#endif
         });
      };
      if (!walletPass.empty()) {
         requestRPC(convo::RPC::Bitcoin::UnlockWallet(rpcEndpoint_, wallet
            , settings_["wallet_pass"].get<std::string>(), 10)
            , [this, tx, signAndSendTX, wallet](const json&)
         {
            requestRPC(convo::RPC::Bitcoin::SignRawTransaction(rpcEndpoint_, wallet
               , tx->fundedHex), signAndSendTX);
         });
      } else {
         requestRPC(convo::RPC::Bitcoin::SignRawTransaction(rpcEndpoint_, wallet
            , tx->fundedHex), signAndSendTX);
      }
   });
   return ProcessingResult::Success;
}

ProcessingResult BitcoinAdapter::processValidateAddr(const std::string& addrStr)
{
   capnp::MallocMessageBuilder msg;
#if 0
   auto rep = msg.initRoot<cs::Response>();
   rep.setSuccess(true);
   try {
      const auto& addr = Address::fromAddressString(addrStr);
      rep.setValidateAddress(true);
   }
   catch (const std::exception& e) {
      rep.setError(e.what());
      rep.setValidateAddress(false);
   }
   sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("validateAddr"
      , rep, meta.replyTo, meta.correlationId));
#endif
   return ProcessingResult::Success;
}

ProcessingResult BitcoinAdapter::processWalletBalance(const std::string& walletId)
{
   const auto& failedResponse = [this](const std::string& errMsg)
   {
      capnp::MallocMessageBuilder msg;
#if 0
      auto rep = msg.initRoot<cs::Response>();
      rep.setSuccess(false);
      rep.setError(errMsg);
      sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("walletBalance"
         , rep, meta.replyTo, meta.correlationId));
#endif
      return ProcessingResult::Error;
   };
   requestRPC(convo::RPC::Bitcoin::WalletBalances(rpcEndpoint_, walletId)
      , [this, failedResponse](const json& response)
   {
      if (response.is_null() || !response.contains("result") || !response["result"].is_object()) {
         return failedResponse("technical failure");
      }
      const auto& result = response["result"];
      if (!result.contains("mine") || !result["mine"].is_object()) {
         return failedResponse("mine is lost: " + response.dump());
      }
      capnp::MallocMessageBuilder msg;
#if 0
      auto rep = msg.initRoot<cs::Response>();
      rep.setSuccess(true);
      auto msgBal = rep.initWalletBalance(1)[0];
      const auto& mine = result["mine"];
      auto msgRPC = msgBal.initRpc();
      walletBalance_ = getWalletBalance(mine);
      msgRPC.setTrusted(walletBalance_.trusted.toString());
      msgRPC.setPending(walletBalance_.pending.toString());
      msgRPC.setImmature(walletBalance_.immature.toString());
      if (!walletBalance_.used.isZero()) {
         msgRPC.setUsed(walletBalance_.used.toString());
      }
      sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("walletBalance"
         , rep, meta.replyTo, meta.correlationId));
#endif
   });
   return ProcessingResult::Success;
}

BitcoinAdapter::Balance BitcoinAdapter::getWalletBalance(const nlohmann::json& mine)
{
   Balance result;
   result.trusted = mine["trusted"].get<double>() * kMult;
   result.pending = mine["untrusted_pending"].get<double>() * kMult;
   result.immature = mine["immature"].get<double>() * kMult;
   if (mine.contains("used")) {
      result.used = mine["used"].get<double>() * kMult;
   }
   return result;
}

void BitcoinAdapter::checkWalletsBalance()
{
   for (auto& wallet : wallets_) {
      requestRPC(convo::RPC::Bitcoin::WalletBalances(rpcEndpoint_, wallet.first)
         , [this, &wallet](const json& response)
      {
         if (response.is_null() || !response.contains("result") || !response["result"].is_object()) {
            pushUpdate(user_, uiUser_, "status:connection failure");
            return;
         }
         const auto& result = response["result"];
         if (!result.contains("mine") || !result["mine"].is_object()) {
            pushUpdate(user_, uiUser_, "status:invalid wallet balance");
            return;
         }
         const auto newBal = getWalletBalance(result["mine"]);
         if (newBal != wallet.second) {
            wallet.second = newBal;
            pushUpdate(user_, uiUser_, json{ {"wallet_balances", {{"id", wallet.first}
               , {"trusted", newBal.trusted}, {"pending", newBal.pending}
               , {"immature", newBal.immature}, {"user", newBal.used}}}}.dump()
               , msg::ContentType::json);

            requestRPC(convo::RPC::Bitcoin::ListReceivedByAddress(rpcEndpoint_
               , wallet.first), [this, walletId=wallet.first](const json& response)
            {
               if (response.is_null() || !response.contains("result") ||
                  !response["result"].is_array()) {
                  pushUpdate(user_, uiUser_, "status:invalid response");
                  return;
               }
               json addresses = json::array({});
               for (const auto& addr : response["result"]) {
                  const auto& address = addr["address"].get<std::string>();
                  const auto& it = addresses_.find(address);

                  auto id = addr["label"].get<std::string>();
                  const auto txN = (uint32_t)addr["txids"].size();
                  if (it == addresses_.end()) {
                     if (id.empty()) {
                        id = std::format("{:04}", lastAddrIndex_);
                     }
                     lastAddrIndex_++;
                  } else {
                     if (it->second.txN == txN) { continue; }
                     id = it->second.id;
                  }

                  const int64_t amount = addr["amount"].get<double>() * kMult;
                  addresses.push_back({ {"address", address}, {"id", id}
                     , {"received", amount}, {"txN", txN } });
                  AddrBalance addrBal{ .txN = txN, .id = id };
                  addrBal.used = amount;
                  addresses_[address] = std::move(addrBal);
               }
               pushUpdate(user_, uiUser_, json{ {"addresses", {
                  {"wallet_id", walletId}, {"data", addresses}}}}.dump()
                  , msg::ContentType::json);

               requestRPC(convo::RPC::Bitcoin::ListUnspent(rpcEndpoint_, walletId, {})
                  , [this, walletId](const json& response)
               {
                  if (response.is_null() || !response.contains("result") ||
                     !response["result"].is_array()) {
                     pushUpdate(user_, uiUser_, "status:invalid response");
                     return;
                  }
                  json msgBals{ {"wallet_id", walletId} };
                  std::unordered_set<std::string> seenAddrs;
                  for (const auto& addr : response["result"]) {
                     const auto& address = addr["address"].get<std::string>();
                     seenAddrs.insert(address);
                     const int64_t amount = addr["amount"].get<double>() * kMult;
                     const auto nbConf = addr["confirmations"].get<uint32_t>();
                     const auto& it = addresses_.find(address);
                     if (it == addresses_.end()) {
                        const auto& id = std::format("{:04}", lastAddrIndex_++);
                        AddrBalance addrBal{ .txN = 1, .id = id };
                        if (nbConf > 2) {
                           addrBal.trusted = amount;
                        } else {
                           addrBal.pending = amount;
                        }
                        addresses_[address] = std::move(addrBal);
                     } else if (it->second.isNew) {
                        if (nbConf > 2) {
                           it->second.trusted += amount;
                        } else {
                           it->second.pending += amount;
                        }
                     } else {
                        if (nbConf > 2) {
                           it->second.trusted = amount;
                        } else {
                           it->second.pending = amount;
                        }
                     }
                  }
                  json msgAddrsBal{ {"wallet_id", walletId}};
                  auto& addresses = msgAddrsBal["data"] = json::array({});
                  for (const auto& addr : seenAddrs) {
                     auto& bal = addresses_[addr];
                     bal.isNew = false;
                     addresses.push_back({ {"address", addr}, {"id", bal.id}
                        , {"confirmed", bal.trusted}, {"unconfirmed", bal.pending}
                        , {"txN", bal.txN}});
                  }
                  pushUpdate(user_, uiUser_, json{ {"addr_balances", msgAddrsBal} }
                     .dump(), msg::ContentType::json);
               });
            });
         }
      });
   }
}
