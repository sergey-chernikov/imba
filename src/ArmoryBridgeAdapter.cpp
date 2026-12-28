#include "ArmoryBridgeAdapter.h"
#include <spdlog/spdlog.h>
#include "ProtoUtils.h"
#if 0
#include "Utils/ArmoryConfig.h"
#include "Utils/BIP150_151.h"
#include "Utils/Cryptography.h"
#define NO_SOCKET_INCLUDES
#include "BridgeAPI/BridgeSocket.h"
#include "BridgeAPI/CppBridge.h"
#include "BridgeAPI/ProtoCommandParser.h"
#endif
#include "Settings.h"

//#include "capnp/Bridge.capnp.h"
//#define MSG_DEBUGGING

//using namespace Armory;
using json = nlohmann::json;
using namespace convo::msg;
using namespace imba;

ArmoryBridgeAdapter::ArmoryBridgeAdapter(const std::shared_ptr<spdlog::logger> &logger
   , const json& settings, bool dumpRPC)
   : imba::Adapter(logger, imba::User::create(imba::Users::Armory), settings, dumpRPC)
   , uiUser_(imba::User::create(imba::Users::UI))
{
   //TODO: create bridge_
#if 0
   auto pushPayloadLbd = [this](std::unique_ptr<Armory::Bridge::
      WritePayload_Bridge> payload)->void
   {
      if (!payload) {
         return logger_->error("[ArmoryBridgeAdapter] no payload");
      }
      try {
         kj::ArrayPtr<const capnp::word> words(reinterpret_cast<const capnp::word*>
            (payload->data.getPtr()), payload->data.getSize() / sizeof(capnp::word));
         capnp::FlatArrayMessageReader reader(words);
         const auto& fromBridge = reader.getRoot<Codec::Bridge::FromBridge>();
         logger_->trace("[ArmoryBridgeAdapter] fromBridge: {}", capn::toJsonStr(fromBridge));
         capnp::MallocMessageBuilder msg;

         switch (fromBridge.which()) {
         case Codec::Bridge::FromBridge::NOTIFICATION:
            msg.setRoot(fromBridge.getNotification());
            {
               const auto msgId = pushUpdate(user_, uiUser_, msg);
#ifdef MSG_DEBUGGING
               logger_->debug("[ArmoryBridgeAdapter] notif #{}: {}", msgId
                  , capn::toJsonStr(msg.getRoot<Codec::Bridge::Notification>().asReader()));
#endif
            }
            break;

         case Codec::Bridge::FromBridge::REPLY: {
            const auto reqMsgId = fromBridge.getReply().getReferenceId();
            Envelope envReq;
            {
               std::lock_guard<std::mutex> lock(mtx_);
               const auto& itReq = requests_.find(reqMsgId);
               if (itReq == requests_.end()) {
                  return logger_->error("[ArmoryBridgeAdapter] unknown reply #{}", reqMsgId);
               }
               envReq = std::move(itReq->second);
               requests_.erase(itReq);
            }
            msg.setRoot(fromBridge.getReply());
            const auto msgId = pushResponse(user_, envReq, msg);
#ifdef MSG_DEBUGGING
            logger_->debug("[ArmoryBridgeAdapter] reply #{} to #{}: {}", msgId
               , envReq.foreignId()
               , capn::toJsonStr(msg.getRoot<Codec::Bridge::RpcReply>().asReader()));
#endif
         }  break;

         default: logger_->error("[ArmoryBridgeAdapter] unknown response type");
         }
      }
      catch (const std::exception& e) {
         logger_->error("[ArmoryBridgeAdapter] failed to parse FromBridge [{}] {}:\n{}"
            , payload->data.getSize(), payload->data.toHexStr(), e.what());
      }
   };
   bridge_->setWriteLambda(pushPayloadLbd);
#endif
}

convo::ProcessingResult ArmoryBridgeAdapter::process(const Envelope &env)
{
   uint64_t referenceId = 0;
#if 0
   if (env.contentType == ContentType::capnp) try {
      auto binData = BinaryData::fromString(env.message);
      auto reader = capn::flatReader(binData);

      if (env.isRequest()) {
         const auto& toBridge = reader.getRoot<Codec::Bridge::ToBridge>();
         abRequest = toBridge.which() != Codec::Bridge::ToBridge::NOTIFICATION;
#ifdef MSG_DEBUGGING
         if (!abRequest) {
            logger_->debug("[ArmoryBridgeAdapter::process::req] #{} notif {}"
               , env.foreignId(), (int)toBridge.getNotification().which());
         }
         else {
            logger_->debug("[ArmoryBridgeAdapter::process::req] #{} {}", env.foreignId()
               , capn::toJsonStr(toBridge));
         }
#endif
         referenceId = toBridge.getReferenceId();
         if (!referenceId) {
            referenceId = env.foreignId();
            capnp::MallocMessageBuilder msg;
            msg.setRoot(toBridge);
            auto msgTo = msg.getRoot<Codec::Bridge::ToBridge>();
            msgTo.setReferenceId(referenceId);
            binData = BinaryData::fromString(capn::SerializeFlat()(msg));
         }
         {
            auto envCopy = env;
            envCopy.message.clear();
            std::lock_guard<std::mutex> lock(mtx_);
            requests_[referenceId] = std::move(envCopy);
         }
         return Bridge::ProtoCommandParser::processData(bridge_, binData) ?
            bs::ProcessingResult::Success : bs::ProcessingResult::Error;
      } else if (env.sender->value() == user_->value()) {
         try {
            auto reader = capn::flatReader(env.message);
            const auto& msgRep = reader.getRoot<Codec::Bridge::RpcReply>();
            if (dumpAPI_) {
               logger_->debug("[{}::process] AB reply #{}: {}", name()
                  , env.foreignId(), capn::toJsonStr(msgRep));
            }
            return cb(msgRep);
         } catch (const std::exception& e) {
            logger_->error("[{}::process] failed to parse ArmoryBridge response #{}/{}: {}"
               , name(), env.foreignId(), env.responseId(), e.what());
            return bs::ProcessingResult::Error;
         }
      }
      return convo::ProcessingResult::Ignored;
   }
   catch (const std::exception& e) {
      logger_->error("[ArmoryBridgeAdapter::process] error: {}", e.what());
      if (abRequest) {
         capnp::MallocMessageBuilder msg;
         auto msgRep = msg.initRoot<Codec::Bridge::FromBridge>().initReply();
         msgRep.setReferenceId(referenceId);
         msgRep.setSuccess(false);
         msgRep.setError(e.what());
         pushResponse(user_, env, msg);
         std::lock_guard<std::mutex> lock(mtx_);
         requests_.erase(referenceId);
      }
      return convo::ProcessingResult::Error;
   }
   else if (env.isRequest() && (env.contentType == ContentType::text)) {
      if (env.message == "connect") {
         connect();
      }
      else if (env.message == "stop") {
         stop();
      }
      else if (env.message == "online") {
         goOnline();
      }
      else {
         return convo::ProcessingResult::Ignored;
      }
      pushResponse(user_, env, {}, ContentType::text);
      return convo::ProcessingResult::Success;
   }
#endif
   return convo::ProcessingResult::Ignored;
}

bool ArmoryBridgeAdapter::processBroadcast(const Envelope& env)
{
   if (env.sender->isSystem()) {
      if (env.contentType == ContentType::text) {
         if (env.message == "START") {
            start();
         }
         else if (env.message == "STOP") {
            stop();
         }
         else { return false; }
         return true;
      }
   }
   if (env.contentType == ContentType::capnp) try {   //to be moved to UI adapter
      auto reader = capn::flatReader(env.message);
#if 0
      const auto& abNotif = reader.getRoot<Codec::Bridge::Notification>();
      if (dumpAPI_) {
         logger_->debug("[{}::processBroadcast] {}", name(), capn::toJsonStr(abNotif));
      }
      switch (abNotif.which()) {
      case Codec::Bridge::Notification::ERROR:
         if (broadcastReqs_.empty()) {
            logger_->error("[{}] ArmoryBridge error: {}", name()
               , std::string{ abNotif.getError() });
         } else {
            const auto& itFirst = broadcastReqs_.cbegin();
            capnp::MallocMessageBuilder msg;
            auto msgRep = msg.initRoot<Codec::Bridge::RpcReply>();
            msgRep.setSuccess(false);
            msgRep.setReferenceId(itFirst->first);
            msgRep.setError(fmt::format("{} {}", std::string{ abNotif.getError() }
            , itFirst->second.toHexStr(true)));
            const auto envResp = message::Envelope::makeResponse(env.sender
               , ownUser_, capn::SerializeFlat()(msg), itFirst->first);
            broadcastReqs_.erase(itFirst);
            process(envResp);
         }
         break;
      case Codec::Bridge::Notification::SETUP_DONE:
         onArmoryDbReady();
         break;
      case Codec::Bridge::Notification::CLEANUP:      break;
      case Codec::Bridge::Notification::DISCONNECTED:
         logger_->info("[{}] ArmoryBridge reconnect in 3s", name());
         pushRequest(ownUser_, abUser_, "stop", bs::message::ContentType::text);
         pushRequest(ownUser_, abUser_, "connect", bs::message::ContentType::text
            , bs::message::bus_clock::now() + std::chrono::seconds{ 3 });
         break;
      case Codec::Bridge::Notification::SCAN_PROGRESS:
         logger_->info("[{}] scan {} progress {}", name(), abNotif.getScanProgress()
            .getPhase(), abNotif.getScanProgress().getProgress());
         break;
      case Codec::Bridge::Notification::READY:
         setCurBlock(abNotif.getReady());
         break;
      case Codec::Bridge::Notification::REFRESH:
         for (const auto& refreshId : abNotif.getRefresh()) {
            refreshIds_.insert(refreshId);
         }
         break;
      case Codec::Bridge::Notification::REGISTER_DONE:
         pushRequest(ownUser_, abUser_, "online", bs::message::ContentType::text);
         break;
      case Codec::Bridge::Notification::UNLOCK_REQUEST:
         for (const auto& cbId : abNotif.getUnlockRequest()) {
            processPasswordPrompt(env.foreignId(), cbId, abNotif.getCounter());
         }
         break;
      case Codec::Bridge::Notification::PRESENT_PUBKEY:
         presentPubKey(env.foreignId(), abNotif.getPresentPubkey()
            , abNotif.getCounter());
         break;
      case Codec::Bridge::Notification::ZERO_CONFS:
         onZCreceived(abNotif.getZeroConfs());
         break;
      case Codec::Bridge::Notification::INVALIDATED_ZCS:
         onZCinvalidated(abNotif.getInvalidatedZcs());
         break;
      case Codec::Bridge::Notification::NEW_BLOCK:
         onNewBlock(abNotif.getNewBlock());
         break;
      default: logger_->info("[{}::processBroadcast] unhandled ArmoryBridge notif {}"
         , name(), (int)abNotif.which());
         break;
      }
#endif
      return true;
   } catch (const std::exception& e) {
      logger_->error("[{}::processBroadcast] failed to parse ArmoryBridge notif: {}"
         , name(), e.what());
      return true;
   }
   return false;
}

bool imba::ArmoryBridgeAdapter::start()
{
   pushUpdate(user_, uiUser_, "start:" + settings_["network"].get<std::string>());
   capnp::MallocMessageBuilder msg;
#if 0
   msg.initRoot<Codec::Bridge::ToBridge>().initWalletManager().setListWallets();
   sendABrequest(msg, [this](const Codec::Bridge::RpcReply::Reader& response)
   {
      if ((response.which() != Codec::Bridge::RpcReply::WALLET_MANAGER) ||
         (response.getWalletManager().which() != Codec::Bridge::WalletManagerReply::LIST_WALLETS)) {
         const std::string errMsg = response.getSuccess() ? "" : response.getError();
         logger_->error("[{}::start::list_wallets] unexpected response {}: {}"
            , name(), (int)response.which(), errMsg);
         return bs::ProcessingResult::Error;
      }
      const auto& wallets = response.getWalletManager().getListWallets();
      std::map<std::string, bool> hotWalletIds;
      if (wallets.size()) {
         for (const auto& wallet : wallets) {
            hotWalletIds[wallet.getWalletId()] = wallet.getStaged();
         }
      } else {
         const auto& hotWalletId = createHotWallet();
         if (hotWalletId.empty()) {
            return bs::ProcessingResult::Error;
         }
         hotWalletIds[hotWalletId] = false;
      }
      capnp::MallocMessageBuilder msg;
      auto msgStage = msg.initRoot<Codec::Bridge::ToBridge>().initWalletManager().initStageWallet();
      msgStage.setStage(true);
      for (const auto& wallet : hotWalletIds) {
         const auto& walletId = wallet.first;
         if (wallet.second) {
            hotWallets_[walletId] = {};
            continue;
         }
         msgStage.setWalletId(walletId);
         sendABrequest(msg, [this, walletId]
         (const Codec::Bridge::RpcReply::Reader& response)
         {
            if (response.getSuccess()) {
               hotWallets_[walletId] = {};
            }
            return bs::ProcessingResult::Success;
         });
      }
      auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>();

      msgReq.initWalletManager().setLoadWallets();
      sendABrequest(msg, [this](const Codec::Bridge::RpcReply::Reader& response)
      {
         if ((response.which() != Codec::Bridge::RpcReply::WALLET_MANAGER) ||
            (response.getWalletManager().which() != Codec::Bridge::WalletManagerReply::LOAD_WALLETS)) {
            const std::string errMsg = response.getError();
            logger_->error("[{}::start::load_wallets] unexpected response {}: {}"
               , name(), (int)response.which(), errMsg);
            return bs::ProcessingResult::Error;
         }
         const auto& wallets = response.getWalletManager().getLoadWallets();
         size_t nbTotalAddresses = 0;
         bool loaded = false;
         std::map<std::string, std::vector<std::pair<BinaryData, bool>>> usedAddresses;
         for (const auto& wallet : wallets) {
            const std::string walletId = wallet.getWalletId();
            if (wallet.getWatchingOnly()) {
               logger_->warn("[{}::start::load_wallet::{}] watching-only wallet"
                  " skipped", name(), walletId);
               continue;
            }
            auto itWallet = hotWallets_.find(walletId);
            if (itWallet == hotWallets_.end()) {
               logger_->warn("[{}::start::load_wallet::{}] unstaged wallet skipped"
                  , name(), walletId);
               continue;
            }
            const auto defAET = static_cast<AddressEntryType>(wallet.getDefaultAddressType());
            if (itWallet->second.accountId.empty() || (defAET == AddressEntryType::P2WPKH)) {
               itWallet->second.accountId = wallet.getAccountId();
            }
            auto& byWallet = usedAddresses[walletId];
            for (const auto& addrData : wallet.getAddressData()) {
               if (!addrData.getIsUsed()) { continue; }
               byWallet.push_back({ BinaryData{ addrData.getPrefixedHash()
                  .begin(), addrData.getPrefixedHash().end() }
                  , addrData.getIsChange() });
               nbTotalAddresses++;
            }
            loaded = true;
         }

         if (loaded) {
            pushRequest(ownUser_, abUser_, "connect", bs::message::ContentType::text);

            for (const auto& byWallet : usedAddresses) {
               auto& wallet = hotWallets_[byWallet.first];
               for (const auto& addr : byWallet.second) {
                  const auto& address = bs::Address::fromPrefixed(addr.first);
                  if (addr.second) {  //to be updated by address balance call
                     wallet.changeAddresses[address] = {};
                  } else { wallet.depoAddresses[address] = {}; }
                  logger_->debug("[{}::load_wallet::{}] {} {}"
                     , name(), byWallet.first, addr.second ? "change" : ""
                     , address.display());
               }
            }
         } else {
            logger_->critical("[{}::start] no wallets (of {}) were loaded"
               , name(), wallets.size());
            hotWallets_.clear();
            return bs::ProcessingResult::Error;
         }
         logger_->info("[{}::load_wallets] {} wallet[s], {} address[es]"
            , name(), usedAddresses.size(), nbTotalAddresses);

         return bs::ProcessingResult::Success;
      });
      return convo::ProcessingResult::Success;
   });
#endif
   return imba::Adapter::start();
}

void ArmoryBridgeAdapter::connect()
{
   capnp::MallocMessageBuilder msg;
#if 0
   auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>();
   auto msgConn = msgReq.initSetup().initConnectToIp();
   msgConn.setIp(Armory::Config::NetworkSettings::dbIP());
   msgConn.setPort(Armory::Config::NetworkSettings::dbPort());
   msgConn.setCallbackId(name());
   const auto msgId = pushRequest(user_, user_, msg, bs::message::bus_clock::now());
   logger_->debug("[{}::connect] #{} {}", name(), msgId
      , capn::toJsonStr(msgReq.asReader()));
#endif
}

bool ArmoryBridgeAdapter::stop()
{
   imba::Adapter::stop();
   capnp::MallocMessageBuilder msg;
#if 0
   auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>();
   msgReq.initSetup().setCleanupDb();
   const auto msgId = pushRequest(user_, user_, msg);

   logger_->debug("[{}::stop] #{} {}", name(), msgId
      , capn::toJsonStr(msgReq.asReader()));
#endif
   return true;
}

void ArmoryBridgeAdapter::goOnline()
{
   capnp::MallocMessageBuilder msg;
#if 0
   auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>();
   msgReq.initSetup().setGoOnline();
   const auto msgId = pushRequest(user_, user_, msg);
   logger_->debug("[{}::goOnline] #{} {}", name(), msgId
      , capn::toJsonStr(msgReq.asReader()));
#endif
}

#if 0 //temporary storage of AB code
auto txHash = BinaryData::fromString(bs::fromHexToStr(txId));
txHash.swapEndian();
capnp::MallocMessageBuilder msg;
auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>().initService().initGetTxsByHash(1);
msgReq.set(0, { txHash.getDataVector().data(), txHash.getDataVector().size() });
sendABrequest(msg, [this, txId, txHash]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if ((response.which() != Codec::Bridge::RpcReply::SERVICE) ||
      (response.getService().which() != Codec::Bridge::BlockchainServiceReply::GET_TXS_BY_HASH)) {
      const std::string errMsg = response.getError();
      logger_->error("[{}::monitor_tx] unexpected response {}: {}"
         , name(), (int)response.which(), errMsg);
      return bs::ProcessingResult::Error;
   }
   capnp::MallocMessageBuilder msg;
   auto notif = msg.initRoot<cs::Notification>();
   for (const auto& txData : response.getService().getGetTxsByHash()) {
      const std::vector<uint8_t> rawTx{ txData.getBody().getRaw()
         .begin(), txData.getBody().getRaw().end() };
      const Tx tx(rawTx.data(), rawTx.size());
      if (!tx.getSize()) {
         logger_->warn("[{}::monitor_tx] uninited tx #{} skipped"
            , name(), txData.getTxIndex());
         continue;
      }
      const auto nTxOut = tx.getNumTxOut();
      const uint32_t confCount = (txData.getHeight() == UINT32_MAX) ? 0
         : curBlock() - txData.getHeight() + 1;
      if (confCount > 0) {
         zcCache_.erase(txHash);
      }
      uint64_t sumOfOwnOutputs = 0;
      std::map<bs::Address, uint64_t> outValues;
      for (unsigned i = 0; i < nTxOut; ++i) {
         const auto txOut = tx.getTxOutCopy(i);
         const auto addr = bs::Address::fromTxOut(txOut);
         outValues[addr] = txOut.getAmount();
      }
      for (auto& wallet : hotWallets_) {
         for (auto& depoAddr : wallet.second.depoAddresses) {
            const auto& itAddr = outValues.find(depoAddr.first);
            if (itAddr != outValues.end()) {
               if (depoAddr.second.spendable != itAddr->second) {
                  depoAddr.second.spendable += itAddr->second;
                  depoAddr.second.txN++;
               }
               sumOfOwnOutputs += itAddr->second;
            }
         }
      }
      if (!sumOfOwnOutputs) {
         for (auto& wallet : hotWallets_) {
            for (auto& changeAddr : wallet.second.changeAddresses) {
               const auto& itAddr = outValues.find(changeAddr.first);
               if (itAddr != outValues.end()) {
                  if (itAddr->second != changeAddr.second.spendable) {
                     changeAddr.second.spendable += itAddr->second;
                     changeAddr.second.txN++;
                  }
                  sumOfOwnOutputs += itAddr->second;
               }
            }
         }
      }
      for (const auto& out : outValues) {
         const auto& addr = out.first.display();
         if (monEvtAddr_.find(addr) != monEvtAddr_.end()) {
            auto msgDepo = notif.initDeposit();
            auto msgAddr = msgDepo.initAddress();
            msgAddr.setAddress(addr);
            auto msgAsset = msgAddr.initAsset();
            msgAsset.setCoin(Coin::BTC);
            msgAsset.setFormat(Format::UTXO);
            msgAsset.setNetwork(::Network::BITCOIN);
            auto msgTX = msgDepo.initTx();
            msgTX.setTxHash(txId);
            msgTX.setConfCount(confCount);
            const auto amount = XBTDecimalAmount::fromRawValue(
               (int64_t)out.second);
            auto msgAmount = msgTX.initAmount();
            msgAmount.setCoin(Coin::BTC);
            msgAmount.setAmount(amount.toString());
            sendNotif(msg, makeDumpFnRPC("monitor_tx", notif));
         }
      }
      if (!sumOfOwnOutputs) {
         sumOfOwnOutputs = tx.getSumOfOutputs();
      }
      auto msgTX = notif.initTx();
      msgTX.setTxHash(txId);
      auto msgAmount = msgTX.initAmount();
      msgAmount.setCoin(Coin::BTC);
      msgAmount.setAmount(XBTDecimalAmount::fromRawValue((int64_t)
         sumOfOwnOutputs).toString());
      msgTX.setConfCount(confCount);
      sendNotif(msg, makeDumpFnRPC("monitor_tx", notif));
   }
   return bs::ProcessingResult::Success;
});


try {
   const auto& lbdGetTXs = [this, cb, minConf, maxConf](const std::string& ledgerId)
   {
      capnp::MallocMessageBuilder msg;
      auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>().initDelegate();
      msgReq.setId(ledgerId);
      msgReq.setGetPageCount();
      sendABrequest(msg, [this, cb, minConf, maxConf, ledgerId]
      (const Codec::Bridge::RpcReply::Reader& response)
      {
         if ((response.which() != Codec::Bridge::RpcReply::DELEGATE) ||
            (response.getDelegate().which() != Codec::Bridge::LedgerDelegateReply::GET_PAGE_COUNT)) {
            const std::string errMsg = response.getSuccess() ? "invalid response" : response.getError();
            logger_->error("[{}::get_ledger::{}] {}: {}", name(), ledgerId, (int)response.which(), errMsg);
            cb({}, errMsg, false);
            return bs::ProcessingResult::Error;
         }
         if (response.getDelegate().getGetPageCount() > 0) {
            capnp::MallocMessageBuilder msg;
            auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>().initDelegate();
            msgReq.setId(ledgerId);
            auto msgReqPages = msgReq.initGetPages();
            msgReqPages.setFirst(0);
            msgReqPages.setLast(response.getDelegate().getGetPageCount() - 1);
            sendABrequest(msg, [this, cb, minConf, maxConf, ledgerId]
            (const Codec::Bridge::RpcReply::Reader& response)
            {
               if ((response.which() != Codec::Bridge::RpcReply::DELEGATE) ||
                  (response.getDelegate().which() != Codec::Bridge::LedgerDelegateReply::GET_PAGES)) {
                  const std::string errMsg = response.getSuccess() ? "invalid response" : response.getError();
                  logger_->error("[{}::get_ledger::{}] {}: {}", name(), ledgerId, (int)response.which(), errMsg);
                  cb({}, errMsg, false);
                  return bs::ProcessingResult::Error;
               }
               std::vector<TxDetail> result;
               const uint32_t minHeight = curBlock() - maxConf;
               const uint32_t maxHeight = curBlock() - minConf;
               for (const auto& page : response.getDelegate().getGetPages()) {
                  for (const auto& tx : page.getLedgers()) {
                     if ((tx.getTxHeight() < minHeight) || (tx.getTxHeight() > maxHeight)) {
                        continue;
                     }
                     const auto txHash = BinaryData{ tx.getTxHash().begin(), tx.getTxHash().end() };
                     TxDetail txDet;
                     txDet.confCount = curBlock() - tx.getTxHeight();
                     txDet.txHash = txHash.toHexStr(true);
                     txDet.amount = XBTDecimalAmount::fromRawValue(tx.getBalance());
                     result.emplace_back(std::move(txDet));
                  }
               }
               cb(result, {}, false);
               return bs::ProcessingResult::Success;
            });
         } else {
            cb({}, {}, true);
         }
         return bs::ProcessingResult::Success;
      });
   };
   const auto& it = ledgerIdByAddr_.find(address);
   if (it != ledgerIdByAddr_.end()) {
      return lbdGetTXs(it->second);
   }
   const auto addr = bs::Address::fromAddressString(address);
   capnp::MallocMessageBuilder msg;
   msg.initRoot<Codec::Bridge::ToBridge>().initWallet().setGetLedgerDelegateIdForScrAddr(
      { (kj::byte*)addr.getDataVector().data(), addr.getDataVector().size() });
   sendABrequest(msg, [this, address, cb, lbdGetTXs]
   (const Codec::Bridge::RpcReply::Reader& response)
   {
      if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
         (response.getWallet().which() != Codec::Bridge::WalletReply::GET_LEDGER_DELEGATE_ID_FOR_SCR_ADDR)) {
         const std::string errMsg = response.getSuccess() ? "invalid response" : response.getError();
         logger_->error("[{}::get_addr_ledger] {}: {}", name(), (int)response.which(), errMsg);
         cb({}, errMsg, false);
         return bs::ProcessingResult::Error;
      }
      const std::string ledgerId = response.getWallet().getGetLedgerDelegateIdForScrAddr();
      logger_->debug("[{}::get_ledger_by_addr::{}] {}", name(), address, ledgerId);
      ledgerIdByAddr_[address] = ledgerId;
      lbdGetTXs(ledgerId);
      return bs::ProcessingResult::Success;
   });
   return;
} catch (const std::exception& e) {
   return cb({}, e.what(), false);
}


void processPasswordPrompt(bs::message::SeqId reqId
   , const std::string& cbId, uint32_t cnt)
{
   capnp::MallocMessageBuilder msg;
   auto msgReq = msg.initRoot<Codec::Bridge::ToBridge>();
   msgReq.setReferenceId(reqId);
   auto notifRep = msgReq.initNotification();
   notifRep.setCounter(cnt);
   notifRep.setSuccess(true);
   const std::string walletPass = settings_.contains("wallet_pass") ?
      settings_["wallet_pass"].get<std::string>() : "";
   notifRep.setUnlockRequest("privpass_" + walletPass);
   sendABrequest(msg, nullptr);
}

void presentPubKey(bs::message::SeqId reqId
   , const std::string& pubKey, uint32_t cnt)
{
   bool match = true;
   const auto& armorySettings = settings_["armory"];
   if (armorySettings.contains("pub_key") && (armorySettings["pub_key"]
      .get<std::string>() != pubKey)) {
      logger_->warn("[{}::presentPubKey] presented public key doesn't match with"
         " the expected", name());
      match = false;
   }
   capnp::MallocMessageBuilder message;
   auto toBridge = message.initRoot<Codec::Bridge::ToBridge>();
   toBridge.setReferenceId(reqId);
   auto notifReply = toBridge.initNotification();
   notifReply.setCounter(cnt);
   notifReply.setPresentPubkey();
   notifReply.setSuccess(match);
   sendABrequest(message, nullptr);
}

void registerUsedAddresses()
{
   if (healthy() != cs::mon::HealthStatus::FULLY_HEALTHY) { return; }
   capnp::MallocMessageBuilder msg;
   msg.initRoot<Codec::Bridge::ToBridge>().initService().setRegisterWallets();
   sendABrequest(msg, [this](const Codec::Bridge::RpcReply::Reader& response)
   {
      logger_->debug("[{}::registerUsedAddresses] {}", name(), response.getSuccess());
      if (response.which() != Codec::Bridge::RpcReply::SERVICE) {
         const std::string errMsg = response.getSuccess() ? "" : response.getError();
         logger_->error("[{}::register_wallets] unexpected response {}: {}"
            , name(), (int)response.which(), errMsg);
         return ProcessingResult::Error;
      }
      return ProcessingResult::Success;
   });
}

void onArmoryDbReady()
{
   healthy_ = true;
   registerUsedAddresses();
}

void onNewBlock(unsigned int height)
{
   setCurBlock(height);

   capnp::MallocMessageBuilder msg;
   auto notif = msg.initRoot<cs::Notification>();
   notif.setNewTop(height);
   sendNotif(msg, makeDumpFnRPC("onNewBlock", notif));

   for (const auto& txHash : monEvtTX_) {
      pushRequest(ownUser_, ownUser_, "monitor_tx:" + txHash, message::ContentType::text);
   }
   checkWalletBalance();

   const auto origZCsize = pendingZCs_.size();
   auto itZC = pendingZCs_.begin();
   while (itZC != pendingZCs_.end()) {
      if ((curBlock() - itZC->second.height) > 2) {
         itZC = pendingZCs_.erase(itZC);
      } else {
         ++itZC;
      }
   }
   const auto nbCleaned = origZCsize - pendingZCs_.size();
   if (nbCleaned) {
      logger_->debug("[{}::onNewBlock] cleaned {} pending ZC entries (of {})"
         , name(), nbCleaned, origZCsize);
   }
}

void onZCreceived(const Codec::Types::TxLedger::Reader& txs)
{
   capnp::MallocMessageBuilder msg;
   auto notif = msg.initRoot<cs::Notification>();
   for (const auto& tx : txs.getLedgers()) {
      const BinaryData txHash(tx.getTxHash().begin(), tx.getTxHash().end());
      message::SeqId bcReqId = 0;
      for (const auto& req : broadcastReqs_) {
         if (req.second == txHash) {
            bcReqId = req.first;
            break;
         }
      }
      if (bcReqId) {
         capnp::MallocMessageBuilder msg;
         auto msgRep = msg.initRoot<Codec::Bridge::RpcReply>();
         msgRep.setSuccess(true);
         msgRep.setReferenceId(bcReqId);
         process(message::Envelope::makeResponse(abUser_, ownUser_
            , capn::SerializeFlat()(msg), bcReqId));
         broadcastReqs_.erase(bcReqId);
      }
      const auto& txId = txHash.toHexStr(true);
      auto msgDepo = notif.initDeposit();
      auto msgAddr = msgDepo.initAddress();

      std::map<bs::Address, uint64_t> addrBalance;
      for (const auto& scrAddr : tx.getScrAddrs()) {
         const auto& addr = bs::Address::fromPrefixed(BinaryData{
            scrAddr.begin(), scrAddr.end() });
         bool isDepositAddr = false;
         for (const auto& wallet : hotWallets_) {
            if (wallet.second.depoAddresses.find(addr) != wallet.second
               .depoAddresses.end()) {
               isDepositAddr = true;
               break;
            }
         }
         if (isDepositAddr) {
            addrBalance[addr] = tx.getBalance();
         } else { continue; }
         msgAddr.setAddress(addr.display());
         auto msgAsset = msgAddr.initAsset();
         msgAsset.setCoin(Coin::BTC);
         msgAsset.setFormat(Format::UTXO);
         msgAsset.setNetwork(::Network::BITCOIN);
         auto msgTX = msgDepo.initTx();
         msgTX.setTxHash(txId);
         msgTX.setConfCount(0);
         auto msgAmount = msgTX.initAmount();
         msgAmount.setCoin(Coin::BTC);
         msgAmount.setAmount(XBTDecimalAmount::fromRawValue(tx.getBalance())
            .toString());
         sendNotif(msg, makeDumpFnRPC("onZCReceived", notif));
      }
      zcCache_[txHash] = addrBalance;
      if (monEvtTX_.find(txId) == monEvtTX_.end()) {
         pendingZCs_[txId] = { tx.getTxHeight(), tx.getBalance() };
         continue;
      }
      auto msgTX = notif.initTx();
      msgTX.setTxHash(txId);
      auto msgAmount = msgTX.initAmount();
      msgAmount.setCoin(Coin::BTC);
      msgAmount.setAmount(XBTDecimalAmount::fromRawValue(tx.getBalance()).toString());
      msgTX.setConfCount(0);
      sendNotif(msg, makeDumpFnRPC("onZCReceived", notif));
      pushRequest(ownUser_, ownUser_, "monitor_tx:" + txId, message::ContentType::text
         , {}, 0, std::chrono::seconds{ 60 });
   }
   checkWalletBalance();
}

void onZCinvalidated(const capnp::List<capnp::Data>::Reader& txHashes)
{
   capnp::MallocMessageBuilder msg;
   auto notif = msg.initRoot<cs::Notification>();
   auto msgTX = notif.initTx();
   auto msgAmount = msgTX.initAmount();
   msgAmount.setCoin(Coin::BTC);
   msgTX.setConfCount(-1);

   for (const auto& hash : txHashes) {
      const BinaryData txHash(hash.begin(), hash.end());
      const auto& txId = txHash.toHexStr(true);
      const auto& it = zcCache_.find(txHash);
      if (it == zcCache_.end()) {
         logger_->debug("[{}::onZCinvalidated] unknown ZC {}", name(), txId);
         continue;
      }
      const auto& itMon = monEvtTX_.find(txId);
      if (itMon == monEvtTX_.end()) {
         pendingZCs_.erase(txId);
      } else {
         monEvtTX_.erase(itMon);
         int64_t sumBalance = 0;
         for (const auto& bal : it->second) {
            sumBalance -= (int64_t)bal.second;
         }
         msgTX.setTxHash(txId);
         msgAmount.setAmount(XBTDecimalAmount::fromRawValue(sumBalance).toString());
         sendNotif(msg, makeDumpFnRPC("onZCinvalidated", notif));
      }
      zcCache_.erase(it);
   }
}

//address balance:
struct Address {
   int nbWallets;
   bs::Address addr;
   bool found{ false };
   AddrBalance balance{};
};
auto addrFound = std::make_shared<Address>(Address{ (int)hotWallets_.size()
   , bs::Address::fromAddressString(address) });

const auto& sendBalanceResponse = [this, address, addrFound, meta]
(const AddrBalance& balPair, bool force = true)
{
   if (!force && (addrFound->nbWallets > 0)) {
      return ProcessingResult::Ignored;
   }
   capnp::MallocMessageBuilder msg;
   auto rep = msg.initRoot<cs::Response>();
   rep.setSuccess(addrFound->found);
   auto msgRep = rep.initGetAddressBalance();
   if (addrFound->found) {
      auto msgAmount = msgRep.initBalance(1)[0];
      msgAmount.setAmount(XBTDecimalAmount::fromRawValue((int64_t)balPair
         .spendable).toString());
      msgAmount.setTxN(balPair.txN);
   } else {
      rep.setError("address doesn't belong to our wallet");
   }
   auto msgAddr = msgRep.initAddress();
   msgAddr.setAddress(address);
   auto msgAsset = msgAddr.initAsset();
   sendResponse(meta.replyTo, msg, meta.correlationId
      , makeDumpFnRPC("addrBalance", rep, meta.replyTo, meta.correlationId));
   return ProcessingResult::Success;
};
capnp::MallocMessageBuilder msgAB;
auto msgWallet = msgAB.initRoot<Codec::Bridge::ToBridge>().initWallet();
msgWallet.setGetAddrCombinedList();
for (auto& wallet : hotWallets_) {
   const bool foundInWallet = (wallet.second.depoAddresses.find(addrFound->addr)
      != wallet.second.depoAddresses.end()) || (wallet.second.changeAddresses
         .find(addrFound->addr) != wallet.second.changeAddresses.end());
   addrFound->found |= foundInWallet;

   if (wallet.second.heightOfBalanceCheck >= curBlock()) {
      addrFound->nbWallets--;
      if (foundInWallet) {
         auto itAddr = wallet.second.depoAddresses.find(addrFound->addr);
         if (itAddr == wallet.second.depoAddresses.end()) {
            itAddr = wallet.second.changeAddresses.find(addrFound->addr);
         }
         return sendBalanceResponse(itAddr->second);
      }
      continue;
   }
   msgWallet.setWalletId(wallet.first);
   msgWallet.setAccountId(wallet.second.accountId);

   sendABrequest(msgAB, [this, &wallet, addrFound, sendBalanceResponse]
   (const Codec::Bridge::RpcReply::Reader& response)
   {
      addrFound->nbWallets--;
      if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
         (response.getWallet().which() != Codec::Bridge::WalletReply::
            GET_ADDR_COMBINED_LIST)) {
         const std::string errMsg = response.getError();
         logger_->error("[{}::processAddrBalance] unexpected response {}: {}"
            , name(), (int)response.which(), errMsg);
      } else {
         wallet.second.spendableBal = 0;
         wallet.second.heightOfBalanceCheck = curBlock();
         bool found = false;

         for (const auto& bal : response.getWallet().getGetAddrCombinedList()
            .getBalances()) {
            wallet.second.spendableBal += bal.getBalances().getSpendable();
            const std::vector<uint8_t> binAddr{ bal.getScrAddr().begin()
               , bal.getScrAddr().end() };
            const auto& addr = bs::Address::fromPrefixed({ binAddr.data()
               , binAddr.size() });

            if (!found && (addr == addrFound->addr)) {
               found = true;
               addrFound->balance = { bal.getBalances().getSpendable()
                  , bal.getBalances().getTxnCount() };
            }
            auto itAddr = wallet.second.depoAddresses.find(addr);
            if (itAddr == wallet.second.depoAddresses.end()) {
               itAddr = wallet.second.changeAddresses.find(addr);
               if (itAddr == wallet.second.changeAddresses.end()) {
                  continue;
               }
            }
            itAddr->second = { bal.getBalances().getSpendable(), bal
               .getBalances().getTxnCount() };
         }
         addrFound->found = found;
      }
      return sendBalanceResponse(addrFound->balance, false);
   });
}
sendBalanceResponse(addrFound->balance, false);

//make transaction:
tx->fnCleanUp = [this](const std::string& signId)
{
   capnp::MallocMessageBuilder msg;
   auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
   msgSigner.setId(signId);
   msgSigner.setCleanup();
   sendABrequest(msg, [](const Codec::Bridge::RpcReply::Reader&)
   { return ProcessingResult::Success; });
};

const auto& cbAddRecipient = [this, tx, cb]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if (!response.getSuccess()) {
      tx->failedReason = response.getError();
      logger_->error("[{}::processWithdraw::add_recipient] error: {}"
         , name(), tx->failedReason);
      cb(tx);
      return ProcessingResult::Error;
   }
   if (--tx->nbRecipients <= 0) {
      cb(tx);
   }
   return ProcessingResult::Success;
};

const auto& cbAddSpender = [this, tx, cbAddRecipient, cb]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if (!response.getSuccess()) {
      tx->failedReason = response.getError();
      logger_->error("[{}::processWithdraw::add_spender] error: {}"
         , name(), tx->failedReason);
      cb(tx);
      return ProcessingResult::Error;
   }
   if (--tx->nbSpenders <= 0) {
      ++tx->nbRecipients;
      capnp::MallocMessageBuilder msg;
      auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
      msgSigner.setId(tx->signId);
      auto msgAddRecip = msgSigner.initAddRecipient();
      const auto& script = tx->destAddress.toScript();
      msgAddRecip.setScript({ script.getPtr(), script.getSize() });
      msgAddRecip.setValue(tx->amount);
      sendABrequest(msg, cbAddRecipient);
   }
   return ProcessingResult::Success;
};

const auto& cbChangeAddr = [this, tx, cbAddRecipient, cb]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
      (response.getWallet().which() != Codec::Bridge::WalletReply::GET_ADDRESS)) {
      tx->failedReason = response.getError();
      logger_->error("[{}::processWithdraw::change_address] unexpected "
         "response {}: {}", name(), (int)response.which(), tx->failedReason);
      cb(tx);
      return ProcessingResult::Error;
   }
   ++tx->nbRecipients;
   tx->changeAddr = bs::Address::fromAddressString(response.getWallet()
      .getGetAddress().getAddressString());
   hotWallets_[tx->walletId].changeAddresses[tx->changeAddr] = {};

   capnp::MallocMessageBuilder msg;
   auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
   msgSigner.setId(tx->signId);
   auto msgAddRecip = msgSigner.initAddRecipient();
   const auto& script = tx->changeAddr.toScript();
   msgAddRecip.setScript({ script.getPtr(), script.getSize() });
   msgAddRecip.setValue(tx->changeAmount);
   sendABrequest(msg, cbAddRecipient);

   return ProcessingResult::Success;
};

const auto& cbPopulateUTXO = [this, tx, cb]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if (!response.getSuccess()) {
      tx->failedReason = response.getError();
      logger_->error("[{}::processWithdraw::populate_utxo] error: {}"
         , name(), tx->failedReason);
      cb(tx);
      return ProcessingResult::Error;
   }
   return ProcessingResult::Success;
};

const auto& cbUTXOs = [this, tx, cbAddSpender, cbPopulateUTXO, cbChangeAddr
, cb](const Codec::Bridge::RpcReply::Reader& response)
{
   if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
      (response.getWallet().which() != Codec::Bridge::WalletReply::GET_UTXOS)) {
      tx->failedReason = response.getError();
      logger_->error("[{}::processWithdraw::get_utxos] unexpected response {}: {}"
         , name(), (int)response.which(), tx->failedReason);
      cb(tx);
      return ProcessingResult::Error;
   }
   const auto& utxos = response.getWallet().getGetUtxos();
   if (!utxos.size()) {
      tx->failedReason = "no UTXOs found";
      cb(tx);
      return ProcessingResult::Error;
   }
   capnp::MallocMessageBuilder msg;
   auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
   msgSigner.setId(tx->signId);
   std::vector<UTXO> utxoVec;

   for (const auto& utxo : utxos) {
      ++tx->nbSpenders;
      const auto& output = utxo.getOutput();
      tx->totalInput += output.getValue();
      auto msgAddSpender = msgSigner.initAddSpenderByOutpoint();
      msgAddSpender.setHash(output.getTxHash());
      msgAddSpender.setTxOutId(output.getTxOutIndex());
      msgAddSpender.setSequence(output.getTxIndex());
      sendABrequest(msg, cbAddSpender);

      auto msgPopUTXO = msgSigner.initPopulateUtxo();
      msgPopUTXO.setHash(output.getTxHash());
      msgPopUTXO.setTxOutId(output.getTxOutIndex());
      msgPopUTXO.setValue(output.getValue());
      msgPopUTXO.setScript(output.getScript());
      sendABrequest(msg, cbPopulateUTXO);

      utxoVec.emplace_back(std::move(UTXO(output.getValue(), output
         .getTxHeight(), output.getTxIndex(), output.getTxOutIndex()
         , BinaryData{ output.getTxHash().begin(), output.getTxHash().end() }
      , BinaryData{ output.getScript().begin(), output.getScript().end() })));
      if (tx->totalInput >= (tx->amount + tx->fee)) {
         break;
      }
   }
   const bool needChange = (tx->totalInput - tx->amount) > (tx->fee +
      bs::Address::getNativeSegwitDustAmount());
   size_t txOutSize = tx->destAddress.getRecipient(bs::XBTAmount((int64_t)
      tx->amount))->getSize();
   if (needChange) { txOutSize *= 2; }
   bs::Address::decorateUTXOs(utxoVec);
   tx->fee = bs::Address::getFeeForMaxVal(utxoVec, txOutSize, tx->feePerByte);
   logger_->debug("[{}::processWithdraw::get_utxos::fee] {}", name(), tx->fee);

   if (needChange) {
      tx->changeAmount = tx->totalInput - tx->amount - tx->fee;
      capnp::MallocMessageBuilder msg;
      auto msgWallet = msg.initRoot<Codec::Bridge::ToBridge>().initWallet();
      msgWallet.setWalletId(tx->walletId);
      try {
         msgWallet.setAccountId(hotWallets_.at(tx->walletId).accountId);
      } catch (const std::exception&) {}
      auto msgGetAddr = msgWallet.initGetAddress();
      msgGetAddr.setChange();
      msgGetAddr.setType((uint32_t)AddressEntryType::P2WPKH);
      sendABrequest(msg, cbChangeAddr);
   }
   return ProcessingResult::Success;
};

capnp::MallocMessageBuilder msg;
msg.initRoot<Codec::Bridge::ToBridge>().initSigner().setGetNew();
sendABrequest(msg, [this, tx, cb]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if ((response.which() != Codec::Bridge::RpcReply::SIGNER) ||
      (response.getSigner().which() != Codec::Bridge::SignerReply::GET_NEW)) {
      tx->failedReason = response.getError();
      logger_->error("[{}::processWithdraw::new_signer] unexpected response {}: {}"
         , name(), (int)response.which(), tx->failedReason);
      cb(tx);
      return ProcessingResult::Error;
   }
   tx->signId = response.getSigner().getGetNew();
   return ProcessingResult::Success;
});

const auto& cbFeeSchedule = [this, tx, cb, cbUTXOs]
(const Codec::Bridge::RpcReply::Reader& response)
{
   tx->feePerByte = tx->fee / 1000.0f;
   if ((response.which() != Codec::Bridge::RpcReply::SERVICE) ||
      (response.getService().which() != Codec::Bridge::BlockchainServiceReply::GET_FEE_SCHEDULE)) {
      const std::string errMsg = response.getError();
      logger_->error("[{}::processWithdraw::fee_schedule] unexpected response {}: {}"
         , name(), (int)response.which(), errMsg);
   } else {
      const auto& feeSchedule = response.getService().getGetFeeSchedule();
      if (feeSchedule.size() > 0) {
         tx->feePerByte = std::max(0.73f, feeSchedule[0].getFeeByte() * 1e5f);
      }
   }
   logger_->debug("[{}::processWithdraw::fpb] {}", name(), tx->feePerByte);
   capnp::MallocMessageBuilder msg;
   auto msgWallet = msg.initRoot<Codec::Bridge::ToBridge>().initWallet();
   msgWallet.initGetUtxos().setValue(tx->amount);
   for (const auto& wallet : hotWallets_) {
      logger_->debug("[{}::processWithdraw::balance] {} {} vs {}", name()
         , wallet.first, wallet.second.spendableBal, tx->amount);
      if (wallet.second.spendableBal < (tx->amount + tx->fee)) { continue; }
      msgWallet.setWalletId(wallet.first);
      msgWallet.setAccountId(wallet.second.accountId);
      tx->walletId = wallet.first;
      break;
   }
   if (tx->walletId.empty()) {
      tx->failedReason = "no wallet has sufficient balance";
      cb(tx);
   } else {
      sendABrequest(msg, cbUTXOs);
   }
   return ProcessingResult::Success;
};
msg.initRoot<Codec::Bridge::ToBridge>().initService().setGetFeeSchedule("ECONOMICAL");
sendABrequest(msg, cbFeeSchedule);


//send TX:
const auto& cbSignedTX = [this, tx, failedResponse, meta]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if ((response.which() != Codec::Bridge::RpcReply::SIGNER) ||
      (response.getSigner().which() != Codec::Bridge::SignerReply::GET_SIGNED_TX)) {
      const std::string errMsg = response.getError();
      logger_->error("[{}::processWithdraw::signed_tx] unexpected response {}: {}"
         , name(), (int)response.which(), errMsg);
      return failedResponse(errMsg);
   }
   const auto& signedTX = response.getSigner().getGetSignedTx();
   const BinaryData binTX(signedTX.begin(), signedTX.end());
   const Tx parsedTX(binTX);
   if (parsedTX.getSize()) {
      tx->txId = parsedTX.getThisHash();
      logger_->debug("[{}::processWithdraw::signed_tx] {}", name()
         , binTX.toHexStr());
   } else {
      logger_->warn("[{}::processWithdraw::signed_tx] failed to parse {}"
         , name(), binTX.toHexStr());
   }
   capnp::MallocMessageBuilder msg;
   auto msgBC = msg.initRoot<Codec::Bridge::ToBridge>().initService()
      .initBroadcastTx();
   msgBC.initRawTxs(1).set(0, signedTX);
   msgBC.setViaRpc();
   broadcastReqs_[sendABrequest(msg, [this, tx, failedResponse, binTX, meta]
   (const Codec::Bridge::RpcReply::Reader& response)->ProcessingResult
   {
      const auto& lbdWithdrawDone = [this, meta, tx]
      {
         capnp::MallocMessageBuilder msg;
         auto msgResp = msg.initRoot<cs::Response>();
         msgResp.setSuccess(true);
         auto msgWithdraw = msgResp.initWithdraw().initTxId();
         msgWithdraw.setTxHash(tx->txId.toHexStr(true));
         auto msgAsset = msgWithdraw.initAsset();
         msgAsset.setCoin(Coin::BTC);
         msgAsset.setNetwork(::Network::BITCOIN);
         msgAsset.setFormat(Format::UTXO);
         sendResponse(meta.replyTo, msg, meta.correlationId
            , makeDumpFnRPC("withdraw", msgResp, meta.replyTo, meta.correlationId));
      };
      if (response.getSuccess()) {
         lbdWithdrawDone();
      } else {
         const std::string errMsg = response.getError();
         if (rpcEndpoint_.empty()) {
            logger_->error("[{}::processWithdraw::broadcast_tx] error: {}"
               , name(), errMsg);
            return failedResponse(errMsg);
         }
         requestRPC(bs::Bitcoin::SendRawTransaction(rpcEndpoint_, binTX.toHexStr())
            , [this, failedResponse, lbdWithdrawDone, errMsg, tx]
            (const json& response)
         {
            std::string txHash;
            if (response.contains("result") && response["error"].is_null()) {
               txHash = response["result"].get<std::string>();
            } else {
               failedResponse(errMsg + response["error"]["message"]
                  .get<std::string>());
               return;
            }
            const auto& txIdHex = tx->txId.toHexStr(true);
            if (txHash != txIdHex) {
               failedResponse("txId mismatch");
               return logger_->warn("[{}::processWithdraw::broadcast_tx] sent tx"
                  " hash {} differs from signed tx id {}", name(), txHash, txIdHex);
            }
            lbdWithdrawDone();
         });
      }
      return ProcessingResult::Success;
   })] = tx->txId;
   return ProcessingResult::Success;
};
const auto& cbResolve = [this, tx, failedResponse, cbSignedTX]
(const Codec::Bridge::RpcReply::Reader& response)
{
   if (!response.getSuccess()) {
      const std::string errMsg = response.getError();
      logger_->error("[{}::processWithdraw::resolve] error: {}", name(), errMsg);
      failedResponse(errMsg);
      return ProcessingResult::Error;
   }
   capnp::MallocMessageBuilder msg;
   auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
   msgSigner.setId(tx->signId);
   auto msgSign = msgSigner.initSignTx();
   msgSign.setWalletId(tx->walletId);
   msgSign.setCallbackId(fmt::format("{}->{}", tx->amount
      , tx->destAddress.display()));
   sendABrequest(msg, [this, tx, failedResponse, cbSignedTX]
   (const Codec::Bridge::RpcReply::Reader& response)
   {
      if (!response.getSuccess()) {
         const std::string errMsg = response.getError();
         logger_->error("[{}::processWithdraw::sign_tx] error: {}", name(), errMsg);
         failedResponse(errMsg);
         return ProcessingResult::Error;
      }
      capnp::MallocMessageBuilder msg;
      auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
      msgSigner.setId(tx->signId);
      msgSigner.setGetSignedTx();
      sendABrequest(msg, cbSignedTX);
      return ProcessingResult::Success;
   });
   return ProcessingResult::Success;
};
capnp::MallocMessageBuilder msg;
auto msgSigner = msg.initRoot<Codec::Bridge::ToBridge>().initSigner();
msgSigner.setId(tx->signId);
msgSigner.setResolve(tx->walletId);
sendABrequest(msg, cbResolve);


//wallet balance:
auto walletBalances = std::make_shared<std::pair<int, WalletBalance>>(
   std::pair<int, WalletBalance>{hotWallets_.size(), WalletBalance{}});
capnp::MallocMessageBuilder msg;
auto msgWallet = msg.initRoot<Codec::Bridge::ToBridge>().initWallet();
msgWallet.setGetBalanceAndCount();
for (auto& wallet : hotWallets_) {
   msgWallet.setWalletId(wallet.first);
   msgWallet.setAccountId(wallet.second.accountId);
   sendABrequest(msg, [this, meta, failedResponse, walletBalances, &wallet]
   (const Codec::Bridge::RpcReply::Reader& response)
   {
      --walletBalances->first;
      if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
         (response.getWallet().which() != Codec::Bridge::WalletReply::GET_BALANCE_AND_COUNT)) {
         const std::string errMsg = response.getSuccess() ? "" : response.getError();
         logger_->error("[{}::wallet_balance] unexpected response {}: {}"
            , name(), (int)response.which(), errMsg);
         return failedResponse(errMsg);
      }
      const auto& balance = response.getWallet().getGetBalanceAndCount();
      if (wallet.second.spendableBal != balance.getSpendable()) {
         wallet.second.spendableBal = balance.getSpendable();
         capnp::MallocMessageBuilder msg;
         auto notif = msg.initRoot<cs::Notification>();
         auto msgBalance = notif.initBalance();
         msgBalance.setCoin(Coin::BTC);
         msgBalance.setFormat(Format::UTXO);
         msgBalance.initUnspent().setConfirmed(XBTDecimalAmount::fromRawValue(
            (int64_t)balance.getSpendable()).toString());
         sendNotif(msg, makeDumpFnRPC("walletBalance", notif));
      }
      walletBalances->second.trusted += XBTDecimalAmount::fromRawValue(
         (int64_t)balance.getSpendable());
      walletBalances->second.pending += XBTDecimalAmount::fromRawValue(
         (int64_t)balance.getUnconfirmed());
      walletBalances->second.used += XBTDecimalAmount::fromRawValue(
         (int64_t)balance.getFull());

      if (walletBalances->first <= 0) {
         capnp::MallocMessageBuilder msg;
         auto rep = msg.initRoot<cs::Response>();
         rep.setSuccess(true);
         auto msgBal = rep.initWalletBalance(1)[0];
         msgBal.setCoin(Coin::BTC);
         msgBal.setFormat(Format::UTXO);
         auto msgBalUnspent = msgBal.initUnspent();
         msgBalUnspent.setConfirmed(walletBalances->second.trusted.toString());
         msgBalUnspent.setConfirming(walletBalances->second.used.toString());
         msgBalUnspent.setZc(walletBalances->second.pending.toString());

         sendResponse(meta.replyTo, msg, meta.correlationId, makeDumpFnRPC("walletBalance"
            , rep, meta.replyTo, meta.correlationId));
      }
   });
}

using ABreplyCb = std::function<bs::ProcessingResult(const Armory::Codec::
   Bridge::RpcReply::Reader&)>;

msg::SeqId sendABrequest(capnp::MessageBuilder& msg, const ABreplyCb& cb)
{
   const auto msgId = pushRequest(ownUser_, abUser_, msg);
   if (cb) {
      abReplyCb_[msgId] = cb;
   }
   if (dumpAPI_) {
      const auto& toBridge = msg.getRoot<Codec::Bridge::ToBridge>().asReader();
      if (toBridge.which() == Codec::Bridge::ToBridge::NOTIFICATION) {
         logger_->trace("[{}::sendABrequest] #{}: notifReply {}", name(), msgId
            , (int)toBridge.getNotification().which());
      } else {
         logger_->debug("[{}::sendABrequest] #{}: {}", name(), msgId
            , capn::toJsonStr(toBridge));
      }
   }
   return msgId;
}

//check wallets balance:
auto walletBalances = std::make_shared<std::pair<int, WalletBalance>>(
   std::pair<int, WalletBalance>{hotWallets_.size(), WalletBalance{}});
capnp::MallocMessageBuilder msg;
auto msgWallet = msg.initRoot<Codec::Bridge::ToBridge>().initWallet();
msgWallet.setGetBalanceAndCount();
for (auto& wallet : hotWallets_) {
   msgWallet.setWalletId(wallet.first);
   msgWallet.setAccountId(wallet.second.accountId);
   sendABrequest(msg, [this, walletBalances, &wallet]
   (const Codec::Bridge::RpcReply::Reader& response)
   {
      --walletBalances->first;
      if ((response.which() != Codec::Bridge::RpcReply::WALLET) ||
         (response.getWallet().which() != Codec::Bridge::WalletReply::GET_BALANCE_AND_COUNT)) {
         const std::string errMsg = response.getSuccess() ? "" : response.getError();
         logger_->error("[{}::check_wallet_balance] unexpected response {}: {}"
            , name(), (int)response.which(), errMsg);
         return bs::ProcessingResult::Error;
      }
      const auto& balance = response.getWallet().getGetBalanceAndCount();
      walletBalances->second.trusted += XBTDecimalAmount::fromRawValue(
         (int64_t)balance.getSpendable());
      walletBalances->second.pending += XBTDecimalAmount::fromRawValue(
         (int64_t)balance.getUnconfirmed());
      walletBalances->second.used += XBTDecimalAmount::fromRawValue(
         (int64_t)balance.getFull());

      if (walletBalances->first <= 0) {
         uint64_t sumOfSpendable = 0;
         for (const auto& w : hotWallets_) {
            sumOfSpendable += w.second.spendableBal;
         }
         if (XBTDecimalAmount::fromRawValue((int64_t)sumOfSpendable) !=
            walletBalances->second.trusted) {
            capnp::MallocMessageBuilder msg;
            auto notif = msg.initRoot<cs::Notification>();
            auto msgBal = notif.initBalance();
            auto msgBalUnspent = msgBal.initUnspent();
            msgBalUnspent.setConfirmed(walletBalances->second.trusted.toString());
            msgBalUnspent.setConfirming(walletBalances->second.used.toString());
            msgBalUnspent.setZc(walletBalances->second.pending.toString());

            sendNotif(msg, makeDumpFnRPC("checkWalletBalance", notif));
         }
      }
      wallet.second.spendableBal = balance.getSpendable();
      return ProcessingResult::Success;
   });
}

#endif
