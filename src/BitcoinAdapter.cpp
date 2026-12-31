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
   if (env.contentType == msg::ContentType::text) {
      if (env.message == "list_wallets") {
         listWallets();
         return ProcessingResult::Success;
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
         listTransactions();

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
   else if (env.isRequest() && (env.contentType == msg::ContentType::json)) try {
      const auto& msg = json::parse(env.message);
      if (msg.contains("set_label")) {
         const auto& msgSL = msg["set_label"];
         requestRPC(convo::RPC::Bitcoin::SetLabel(rpcEndpoint_, msgSL["address"]
            .get<std::string>(), msgSL["label"].get<std::string>())
            , [this, env](const json& response)
         {
            if (response.is_null()) {
               pushResponse(user_, env, "error");
            } else {
               pushResponse(user_, env, {});
            }
         });
      } else if (msg.contains("is_addr_valid")) {
         return processValidateAddr(env, msg["is_addr_valid"].get<std::string>());
      } else if (msg.contains("tx_details")) {
         return processTxDetails(env, msg["tx_details"].get<std::string>());
      } else if (msg.contains("ext_tx_details")) {
         static const std::string reqExtTxDet{ "ext_tx_details" };
         const auto& txId = msg[reqExtTxDet];
         requestRPC(convo::RPC::Bitcoin::GetRawTransaction(rpcEndpoint_, txId, 2)
            , [this, env, txId](const json& response)
         {
            if (response.is_null() || response["result"].is_null()) {
               pushResponse(user_, env, json{ {reqExtTxDet, {{"txid", txId}}} }.dump()
                  , msg::ContentType::json);
               return;
            }
            if (response.contains("result") && response["result"].is_object()) {
               const auto& msgResult = response["result"];
               if (msgResult.contains("hex")) {
                  processDecodeTx(reqExtTxDet, env, txId, msgResult["hex"]
                     .get<std::string>());
               } else {
                  pushResponse(user_, env, json{ {reqExtTxDet, {{"txid", txId}}} }.dump()
                     , msg::ContentType::json);
               }
            }
         });
      } else if (msg.contains("import_address")) {
         const auto& msgIA = msg["import_address"];
         const auto& wallet = msgIA["wallet"].get<std::string>();
         requestRPC(convo::RPC::Bitcoin::ImportAddress(rpcEndpoint_, wallet
            , msgIA["address"].get<std::string>(), msgIA["label"].get<std::string>())
            , [this, env, wallet](const json& response)
         {
            pushResponse(user_, env, {});
            checkWalletsBalance();
         });
      } else if (msg.contains("new_address")) {
         const auto& msgNA = msg["new_address"];
         const auto& wallet = msgNA["wallet"].get<std::string>();
         requestRPC(convo::RPC::Bitcoin::NewAddress(rpcEndpoint_, wallet
            , msgNA["type"].get<std::string>(), msgNA["label"].get<std::string>())
            , [this, env, wallet](const json& res)
         {
            if (res.contains("result") && !res["result"].is_null() && res["error"].is_null()) {
            } else {
               const auto& errMsg = res["error"]["message"].get<std::string>();
               logger_->error("[{}::new_address] invalid result: {}", name(), errMsg);
            }
            pushResponse(user_, env, {});
            listAddresses(wallet);
         });

      } else {
         logger_->warn("[{}:process] #{} unknown request {} from {}", name()
            , env.foreignId(), env.message, env.sender->name());
         return ProcessingResult::Ignored;
      }
      return ProcessingResult::Success;
   }
   catch (const std::exception&) {
      return ProcessingResult::Error;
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
            return convo::ProcessingResult::Error;
         });
         return convo::ProcessingResult::Error;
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
      return ProcessingResult::Success;
   });
   return ProcessingResult::Success;
}

ProcessingResult BitcoinAdapter::processValidateAddr(const convo::msg::Envelope& env
   , const std::string& addrStr)
{
   const auto& sendResponse = [this, env, addrStr](bool valid)
   {
      pushResponse(user_, env, json{ {"is_addr_valid", {{"address", addrStr}
         , {"valid", valid}}}}.dump(), msg::ContentType::json);
   };
   requestRPC(convo::RPC::Bitcoin::ValidateAddress(rpcEndpoint_, addrStr)
      , [this, sendResponse](const json& response)
   {
      if (response.is_null()) { return sendResponse(false); }
      if (response.contains("result") && response["result"].is_object()) {
         return sendResponse(response["result"]["isvalid"].get<bool>());
      }
      sendResponse(false);
   });
   return ProcessingResult::Success;
}

convo::ProcessingResult BitcoinAdapter::processTxDetails(const convo::msg::Envelope& env
   , const std::string& txId)
{
   requestRPC(convo::RPC::Bitcoin::GetTransaction(rpcEndpoint_, {}, txId)
      , [this, env, txId](const json& response)
   {
      static const std::string req{ "tx_details" };
      if (response.is_null()) {
         pushResponse(user_, env, json{ {req, {{"txid", txId}}}}.dump()
            , msg::ContentType::json);
         return;
      }
      if (response.contains("result") && response["result"].is_object()) {
         const auto& msgResult = response["result"];
         processDecodeTx(req, env, txId, msgResult["hex"].get<std::string>()
            , msgResult.contains("wtxid") ? msgResult["wtxid"].get<std::string>()
            : std::string{});
      }
   });

   return convo::ProcessingResult::Success;
}

convo::ProcessingResult BitcoinAdapter::processDecodeTx(const std::string& req
   , const convo::msg::Envelope& env, const std::string& txId
   , const std::string& rawTX, const std::string& wtxId)
{
   if (rawTX.empty()) { return convo::ProcessingResult::Error; }
   struct Output {
      double   amount;
      std::string address;
      std::string type;
   };
   struct TxDetails {
      std::string wtxid;
      unsigned size;
      unsigned vsize;
      unsigned weight;
      unsigned locktime;
      std::vector<std::pair<std::string, int>>  inputs;
      std::vector<Output>  outputs;
   };
   const auto& sendResponse = [this, req, env, txId](const TxDetails& txDet)
   {
      json msgTxDet = { {"txid", txId} };
      if (!txDet.wtxid.empty()) {
         msgTxDet["wtxid"] = txDet.wtxid;
      }
      if (txDet.size) { msgTxDet["size"] = txDet.size; }
      if (txDet.vsize) { msgTxDet["vsize"] = txDet.vsize; }
      if (txDet.weight) { msgTxDet["weight"] = txDet.weight; }
      msgTxDet["locktime"] = txDet.locktime;
      json msgInputs = json::array({});
      for (const auto& in : txDet.inputs) {
         msgInputs.push_back({ {"txid", in.first}, {"vout", in.second} });
      }
      msgTxDet["inputs"] = msgInputs;
      json msgOutputs = json::array({});
      for (const auto& out : txDet.outputs) {
         msgOutputs.push_back({ {"address", out.address}, {"amount", out.amount}
            , {"type", out.type} });
      }
      msgTxDet["outputs"] = msgOutputs;
      //logger_->debug("[{}:TX:details] {}", name(), msgTxDet.dump());
      pushResponse(user_, env, json{ {req, msgTxDet} }.dump(), msg::ContentType::json);
   };
   requestRPC(convo::RPC::Bitcoin::DecodeRawTransaction(rpcEndpoint_
      , rawTX), [this, sendResponse, txId, wtxId]
      (const json& response)
   {
      if (response.is_null()) { return sendResponse({}); }
      const auto& msg = response["result"];
      TxDetails txDet{ .wtxid = (wtxId != txId) ? wtxId : "", .size =
         msg["size"].get<unsigned>(), .vsize = msg["vsize"].get<unsigned>()
         , .weight = msg["weight"].get<unsigned>(), .locktime =
         msg["locktime"].get<unsigned>() };
      for (const auto& vin : msg["vin"]) {
         txDet.inputs.push_back({ vin["txid"].get<std::string>()
            , vin["vout"].get<int>() });
      }
      for (const auto& vout : msg["vout"]) {
         Output out{ .amount = vout["value"].get<double>() };
         if (vout.contains("scriptPubKey") && vout["scriptPubKey"].is_object()) {
            const auto& script = vout["scriptPubKey"];
            out.address = script["address"].get<std::string>();
            out.type = script["type"].get<std::string>();
         }
         txDet.outputs.emplace_back(std::move(out));
      }
      sendResponse(txDet);
   });
   return convo::ProcessingResult::Success;
}

BitcoinAdapter::Balance BitcoinAdapter::getWalletBalance(const nlohmann::json& mine)
{
   Balance result{};
   result.trusted = (int64_t)(mine["trusted"].get<double>() * kMult);
   result.pending = (int64_t)(mine["untrusted_pending"].get<double>() * kMult);
   result.immature = (int64_t)(mine["immature"].get<double>() * kMult);
   if (mine.contains("used")) {
      result.used = (int64_t)(mine["used"].get<double>() * kMult);
   }
   return result;
}

void BitcoinAdapter::listAddresses(const std::string& wallet)
{
   requestRPC(convo::RPC::Bitcoin::ListReceivedByAddress(rpcEndpoint_
      , wallet), [this, wallet](const json& response)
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
         std::string id;
         const auto txN = (uint32_t)addr["txids"].size();
         if (it == addresses_.end()) {
            id = std::format("#{:04}", lastAddrIndex_++);
         } else {
            if (it->second.txN == txN) { continue; }
            id = it->second.id;
         }

         const auto amount = (int64_t)(addr["amount"].get<double>() * kMult);
         addresses.push_back({ {"address", address}, {"id", id}, {"label"
            , addr["label"].get<std::string>()}, {"received", amount}
            , {"txN", txN } });
         AddrBalance addrBal{ .txN = txN, .id = id };
         addrBal.used = amount;
         addresses_[address] = std::move(addrBal);
      }
      pushUpdate(user_, uiUser_, json{ {"addresses", {
         {"wallet_id", wallet}, {"data", addresses}}} }.dump()
         , msg::ContentType::json);
   });
}

void BitcoinAdapter::getSpendableAddresses(const std::string& wallet)
{
   requestRPC(convo::RPC::Bitcoin::ListUnspent(rpcEndpoint_, wallet, {})
      , [this, wallet](const json& response)
   {
      if (response.is_null() || !response.contains("result") ||
         !response["result"].is_array()) {
         pushUpdate(user_, uiUser_, "status:invalid response");
         return;
      }
      std::unordered_set<std::string> seenAddrs;
      for (const auto& addr : response["result"]) {
         const auto& address = addr["address"].get<std::string>();
         seenAddrs.insert(address);
         const auto amount = (int64_t)(addr["amount"].get<double>() * kMult);
         const auto nbConf = addr["confirmations"].get<uint32_t>();
         const auto& it = addresses_.find(address);
         if (it == addresses_.end()) {
            const auto& id = std::format("#{:04}", lastAddrIndex_++);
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
      json msgAddrsBal{ {"wallet_id", wallet} };
      auto& addresses = msgAddrsBal["data"] = json::array({});
      for (const auto& addr : seenAddrs) {
         auto& bal = addresses_[addr];
         bal.isNew = false;
         addresses.push_back({ {"address", addr}, {"id", bal.id}
            , {"confirmed", bal.trusted}, {"unconfirmed", bal.pending}
            , {"txN", bal.txN} });
      }
      pushUpdate(user_, uiUser_, json{ {"addr_balances", msgAddrsBal} }
         .dump(), msg::ContentType::json);
   });
}

void BitcoinAdapter::listTransactions()
{
   requestRPC(convo::RPC::Bitcoin::ListTransactions(rpcEndpoint_, numTXsToSkip_)
      , [this](const json& response)
   {
      if (response.is_null() || !response.contains("result") ||
         !response["result"].is_array()) {
         pushUpdate(user_, uiUser_, "status:invalid response");
         return;
      }
      const auto& txs = response["result"];
      if (txs.empty()) { return; }
      numTXsToSkip_ += (unsigned)txs.size();
      pushUpdate(user_, uiUser_, json{ {"transactions", txs}}.dump()
         , msg::ContentType::json);
   });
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
         const auto& newBal = getWalletBalance(result["mine"]);
         if (newBal != wallet.second) {
            wallet.second = newBal;
            pushUpdate(user_, uiUser_, json{ {"wallet_balances", {{"id", wallet.first}
               , {"trusted", newBal.trusted}, {"pending", newBal.pending}
               , {"immature", newBal.immature}, {"user", newBal.used}}}}.dump()
               , msg::ContentType::json);

            listAddresses(wallet.first);
            getSpendableAddresses(wallet.first);
         }
      });
   }
}
