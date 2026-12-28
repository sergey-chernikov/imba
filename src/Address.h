#ifndef __ADDRESS_H__
#define __ADDRESS_H__

#include <string>
#if 0
#include "Utils/BinaryData.h"
#include "Wallets/Addresses.h"
#include "TxClasses.h"
#endif
#include "base/SerDeser.h"

namespace imba {
   class Address //: public BinaryData
   {
   private:
      ///Address(const BinaryDataRef& data, AddressEntryType aet);
      //Address(const BinaryDataRef& data);
   public:
      //static AddressEntryType mapTxOutScriptType(TxOutScriptType);

   public:
      enum Format {
         Unknown,
         Base58,
         Hex,
         Bech32,
         Binary,
         String
      };

      Address(void)// : BinaryData()
      {}

      Address(const Address&) = default;

      bool operator==(const Address &) const;
#if 0
      bool operator==(const BinaryData &pfx) const { return prefixed() == pfx; }
      bool operator!=(const Address &addr) const { return !((*this) == addr); }
      bool operator!=(const BinaryData &prefixed) const { return id() != prefixed; }
      bool operator<(const Address &addr) const { return (id() < addr.id()); }
      bool operator<(const BinaryData &prefixed) const { return (id() < prefixed); }
      bool operator>(const Address &addr) const { return (id() > addr.id()); }
      bool operator>(const BinaryData &prefixed) const { return (id() > prefixed); }
#endif
      //AddressEntryType getType() const { return aet_; }
      Format format() const { return format_; }
#if 0
      bool isValid() const;
      void clear();
      std::string display() const;
#endif
#if 0
      BinaryData prefixed() const;
      BinaryData unprefixed() const;
      BinaryData id() const;

      std::shared_ptr<Armory::Signing::ScriptRecipient> getRecipient(const convo::FixedDecimalValue&) const;
#endif
      size_t getInputSize() const;
      size_t getWitnessDataSize() const;  // returns UINT32_MAX if irrelevant

      //static Address fromHash(const BinaryData &hash);

      //static Address fromPubKey(const BinaryData &data, AddressEntryType aet);
      //static Address fromTxOut(const TxOut &);
      //static Address fromUTXO(const UTXO &);
      //static Address fromRecipient(const std::shared_ptr<Armory::Signing::ScriptRecipient> &);
      //static Address fromScript(const BinaryData&);
      //BinaryData toScript() const;
      static Address fromAddressString(const std::string&);
      //static Address fromAddressEntry(const AddressEntry&);
      //static Address fromMultisigScript(const BinaryData&, AddressEntryType);
      //static Address fromPrefixed(const BinaryData &);

      static size_t getPayoutWitnessDataSize();

      static uint64_t getNativeSegwitDustAmount();
      static uint64_t getNestedSegwitDustAmount();

      // Try to initialize txinRedeemSizeBytes_, witnessDataSizeBytes_ and isInputSW_.
      // Usually used to calculate TX vsize.
      //static void decorateUTXOs(std::vector<UTXO> &utxos);
      //static std::vector<UTXO> decorateUTXOsCopy(const std::vector<UTXO> &utxos);
      // Compute fee for max value (copied from CoinSelection::getFeeForMaxVal).
      //static uint64_t getFeeForMaxVal(const std::vector<UTXO> &utxos, size_t txOutSize, float feePerByte);

   private:
      Format               format_ = Format::Unknown;
      //AddressEntryType     aet_{ Default };
   };
}  //namespace imba

#endif //__ADDRESS_H__
