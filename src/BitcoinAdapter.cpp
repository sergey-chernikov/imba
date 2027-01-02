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
      } else if (msg.contains("estimate_fee")) {
         const auto& msgEstFee = msg["estimate_fee"];
         logger_->debug("[{}:process:estimate_fee] #{} {}", name(), env.foreignId()
            , Settings::dump(msgEstFee));
         try {
            return processFeeEst(env, msgEstFee);
         } catch (const std::exception& e) {
            logger_->error("[{}:process:estimate_fee] #{}: {}", name()
               , env.foreignId(), e.what());
            return ProcessingResult::Error;
         }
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

ProcessingResult BitcoinAdapter::processFeeEst(const msg::Envelope& env, const json& tx)
{
   makeRawTX(tx, [this, env, tx]
      (const std::string& wallet, const std::string& rawTX, double fee)
   {
      if (fee < 0) {
         pushResponse(user_, env, json{ {"estimate_fee", {{"error", rawTX}}}}
            .dump(), msg::ContentType::json);
      } else {
         requestRPC(convo::RPC::Bitcoin::EstimateSmartFee(rpcEndpoint_, 6)
            , [this, env, tx, rawTX](const json& response)
         {
            double fpb = tx["fpb"].get<double>() / kMult;
            if (!response.is_null() && response.contains("result")) {
               const auto& result = response["result"];
               if (result.contains("feerate")) {
                  fpb = result["feerate"].get<double>() / 1000.0;
               }
            }
            requestRPC(convo::RPC::Bitcoin::DecodeRawTransaction(rpcEndpoint_, rawTX)
               , [this, env, fpb](const json& response)
            {
               if (response.is_null()) {
                  pushResponse(user_, env, json{ {"estimate_fee", {{"error", "invalid response"}}} }
                  .dump(), msg::ContentType::json);
                  return;
               }
               const auto& result = response["result"];
               const auto vsize = result["vsize"].get<unsigned>();
               double fee = (double)vsize * fpb;
               pushResponse(user_, env, json{ {"estimate_fee", {{"fee", fee}
                  , {"vsize", vsize}, {"weight", result["weight"].get<unsigned>()}
                  , {"fpb", fpb * (double)kMult}}}}
                  .dump(), msg::ContentType::json);
            });
         });
      }
   }, false);
   return ProcessingResult::Success;
}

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
   getAddressTXs(address, [this, address](const std::vector<TxDetail>& txs
      , const std::string& errMsg, bool retry)
   {
      capnp::MallocMessageBuilder msg;
   });
   return ProcessingResult::Success;
}

void BitcoinAdapter::makeRawTX(const json& tx, const TransactionCb& cb, bool funded)
{
   std::unordered_map<std::string, json> txOutsByWallet, txInsByWallet;
   json txOuts = json::array({});
   for (const auto& out : tx["outputs"]) {
      txOuts.push_back({ {out["address"].get<std::string>(), out["amount"].get<double>()} });
   }
   for (const auto& password : tx["passwords"]) {
      if (txOuts.is_null() || txOuts.empty()) { break; }
      const auto& wallet = password["wallet"].get<std::string>();
      double sumOutAmount = 0;
      for (const auto& txOut : txOuts) {
         for (const auto& [addr, amount] : txOut.items()) {
            sumOutAmount += amount.get<double>();
         }
      }
      double sumInAmount = 0;
      json txInputs = json::array({});
      for (const auto& input : tx["inputs"]) {
         if (input["wallet"].get<std::string>() != wallet) { continue; }
         sumInAmount += input["amount"].get<double>();
         txInputs.push_back({ {"txid", input["txid"].get<std::string>()}
            , {"vout", input["vout"].get<int>()}});
      }
      txInsByWallet[wallet] = txInputs;
      const double diff = sumInAmount - sumOutAmount - tx["fee"].get<double>();
      if (diff >= -5e9) {
         if (diff > 0.000002) {  //200sat
            const auto& change = tx["change"];
            txOuts.push_back({ {change["address"].get<std::string>(), convo::
               FixedDecimalValue(diff, 8).toDouble()}});
         }
         txOutsByWallet[wallet] = std::move(txOuts);
      } else {
         if (dumpAPI_) {
            logger_->debug("[{}:makeRawTX:{}] diff={}, sumIn={}, sumOut={}"
               , name(), wallet, diff, sumInAmount, sumOutAmount);
         }
         auto txOutsCopy = txOuts;
         for (int i = txOutsCopy.size() - 1; i >= 0; --i) {
            if (sumInAmount <= 0) { break; }
            for (auto& [addr, amount] : txOutsCopy[i].items()) {
               const auto amountVal = amount.get<double>();
               if (amountVal <= sumInAmount) {
                  sumInAmount -= amountVal;
                  txOuts.erase(i);
               } else {
                  amount = sumInAmount;
                  txOuts[i][addr] = amountVal - sumInAmount;
                  sumInAmount = 0;
               }
            }
         }
         txOutsByWallet[wallet] = txOutsCopy;
      }
   }
   if (dumpAPI_) {
      logger_->debug("[{}:makeRawTX] {}", name(), txOutsByWallet.size());
      for (const auto& out : txOutsByWallet) {
         logger_->debug("[{}:makeRawTX:{}] outputs: {}\ninputs: {}", name()
            , out.first, out.second.dump(), txInsByWallet.at(out.first).dump());
      }
   }
   for (const auto& byWallet : txOutsByWallet) {
      requestRPC(convo::RPC::Bitcoin::CreateRawTransaction(rpcEndpoint_
         , byWallet.first, byWallet.second, txInsByWallet.at(byWallet.first))
         , [this, cb, wallet=byWallet.first, funded](const json& response)
      {
         std::string txRaw;
         if (response.contains("result") && !response["result"].is_null() &&
            response["error"].is_null()) {
            txRaw = response["result"].get<std::string>();
         } else {
            logger_->error("[{}::makeRawTX:{}] invalid response: {}", name()
               , wallet, response.dump());
            return cb(wallet, response["error"]["message"].get<std::string>(), -1);
         }
         if (funded) {
            requestRPC(convo::RPC::Bitcoin::FundRawTransaction(rpcEndpoint_, wallet, txRaw)
               , [this, cb, wallet](const json& response)
            {
               if (response.contains("result") && !response["result"].is_null() &&
                  response["error"].is_null()) {
                  cb(wallet, response["result"]["hex"].get<std::string>()
                     , response["result"]["fee"].get<double>());
               } else {
                  logger_->error("[{}:makeRawTX:{}] invalid fund response: {}"
                     , name(), wallet, response.dump());
                  cb(wallet, response["error"]["message"].get<std::string>(), -1);
               }
            });
         } else {
            cb(wallet, txRaw, 0);
         }
      });
   }
}

ProcessingResult BitcoinAdapter::processSendTX(const json& tx)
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
   makeRawTX(tx, [this, tx, failedResponse](const std::string& wallet
      , const std::string& rawTX, double fee)
   {
      if (fee < 0) {
         return failedResponse(rawTX);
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
#if 0
            capnp::MallocMessageBuilder msg;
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
#if 0 //FIXME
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
#endif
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
         std::pair<std::string, double> outp = {std::format("{}:{}", addr["txid"]
            .get<std::string>(), addr["vout"].get<int>()), addr["amount"].get<double>() };
         const auto nbConf = addr["confirmations"].get<uint32_t>();
         const auto& it = addresses_.find(address);
         if (it == addresses_.end()) {
            const auto& id = std::format("#{:04}", lastAddrIndex_++);
            AddrBalance addrBal{ .txN = 1, .id = id, .outpoints = {outp} };
            if (nbConf > 2) {
               addrBal.trusted = amount;
            } else {
               addrBal.pending = amount;
            }
            addresses_[address] = std::move(addrBal);
         } else if (it->second.isNew) {
            it->second.outpoints.emplace(outp);
            if (nbConf > 2) {
               it->second.trusted += amount;
            } else {
               it->second.pending += amount;
            }
         } else {
            it->second.outpoints.emplace(outp);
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
         auto outpoints = json::array({});
         for (const auto& outp : bal.outpoints) {
            const auto it = outp.first.find(':');
            outpoints.push_back({ {"txid", outp.first.substr(0, it)}, {"vout"
               , std::stoi(outp.first.substr(it + 1))}, {"amount", outp.second}});
         }
         addresses.push_back({ {"address", addr}, {"id", bal.id}
            , {"confirmed", bal.trusted}, {"unconfirmed", bal.pending}
            , {"txN", bal.txN}, {"outpoints", outpoints}});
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
