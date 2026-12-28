CMAKE_MINIMUM_REQUIRED( VERSION 3.10 )
SET (CMAKE_CXX_STANDARD 20)

PROJECT(BitcoinArmory)

SET(CPP_FOR_SWIG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/BitcoinArmory/cppForSwig)

INCLUDE_DIRECTORIES(${CPP_FOR_SWIG_ROOT}/lmdbpp)
INCLUDE_DIRECTORIES(${CPP_FOR_SWIG_ROOT}/chacha20poly1305)

FILE(GLOB CHACHA20POLY1305_SOURCES ${CPP_FOR_SWIG_ROOT}/chacha20poly1305/*.c)

SET (SOURCES
   ${CPP_FOR_SWIG_ROOT}/Wallets/Accounts/AccountTypes.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Accounts/AddressAccounts.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Accounts/MetaAccounts.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Addresses.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/ArmoryConfig.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/AssetEncryption.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Assets.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Accounts/AssetAccounts.cpp
   ${CPP_FOR_SWIG_ROOT}/AsyncClient.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/AuthorizedPeers.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/BCTX.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/BinaryData.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/BIP150_151.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/BIP15x_Handshake.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/BIP32_Node.cpp
   ${CPP_FOR_SWIG_ROOT}/Node/BitcoinP2P.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/BitcoinSettings.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/Blockchain.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockDataMap.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockObj.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/StoredBlockObj.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/txio.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/BridgeSocket.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/BlockchainDbClient.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/CppBridge.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/PassphrasePrompt.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/ProtoCommandParser.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/Wallets/Container.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/Wallets/Loader.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/Wallets/Manager.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/Wallets/Notifications.cpp
   ${CPP_FOR_SWIG_ROOT}/BridgeAPI/Wallets/TxIOCache.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/BtcUtils.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/Cryptography.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/CoinSelection.cpp
   ${CPP_FOR_SWIG_ROOT}/DBClientClasses.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/DBUtils.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/DecryptedDataContainer.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/DerivationScheme.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/EncryptedDB.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/FileUtils.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/HttpMessage.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/JSON_codec.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/GetPassphrase.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/KDF.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/LegacySigner.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Progress.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/PSBT.cpp
   ${CPP_FOR_SWIG_ROOT}/Ledgers/Context.cpp
   ${CPP_FOR_SWIG_ROOT}/Ledgers/HistoryPager.cpp
   ${CPP_FOR_SWIG_ROOT}/Ledgers/LedgerEntry.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/lmdb_wrapper.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/log.cpp
   ${CPP_FOR_SWIG_ROOT}/Node/nodeRPC.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/OpCodes.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/ReentrantLock.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/ResolverFeed.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/ResolverFeed_Wallets.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/Script.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/ScriptRecipient.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/ScriptSpender.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/StackItems.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/SecureBinaryData.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Seeds/Backups.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Seeds/Seeds.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/Signer.cpp
   ${CPP_FOR_SWIG_ROOT}/Network/SocketObject.cpp
   ${CPP_FOR_SWIG_ROOT}/Network/StringSockets.cpp
   ${CPP_FOR_SWIG_ROOT}/TerminalPassphrasePrompt.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/Transactions.cpp
   ${CPP_FOR_SWIG_ROOT}/TxClasses.cpp
   ${CPP_FOR_SWIG_ROOT}/Signer/TxEvalState.cpp
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/TxHashFilters.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/TxOutScrRef.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/Types.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/UniversalTimer.cpp
   ${CPP_FOR_SWIG_ROOT}/Utils/varint.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/WalletFileInterface.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/WalletHeader.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/WalletIdTypes.cpp
   ${CPP_FOR_SWIG_ROOT}/Wallets/Wallets.cpp
   ${CPP_FOR_SWIG_ROOT}/Network/WebSocketClient.cpp
   ${CPP_FOR_SWIG_ROOT}/Network/WebSocketMessage.cpp
#   ${CPP_FOR_SWIG_ROOT}/ZeroConfNotifications.cpp
   ${CPP_FOR_SWIG_ROOT}/ZeroConf/Utils.cpp
   ${CPP_FOR_SWIG_ROOT}/hkdf/hkdf.c
   ${LMDB_DIR}/mdb.c
   ${LMDB_DIR}/midl.c
   ${CPP_FOR_SWIG_ROOT}/lmdbpp/lmdbpp.cpp
   ${CPP_FOR_SWIG_ROOT}/chacha20poly1305/chacha.c
   ${CPP_FOR_SWIG_ROOT}/chacha20poly1305/chachapoly_aead.c
   ${CPP_FOR_SWIG_ROOT}/chacha20poly1305/poly1305.c
   )

   SET(IN_DIR ${CPP_FOR_SWIG_ROOT}/capnp)
   SET(OUT_DIR ${PATH_TO_GENERATED}/capnp)

   FILE(MAKE_DIRECTORY ${OUT_DIR})
   FILE(GLOB PROTO_FILES ${IN_DIR}/*.capnp)
   #workaround: C++ compiler plugin should reside in the same dir as proto file being compiled
   FILE(INSTALL ${CAPN_CPP_COMPILER_PLUGIN} DESTINATION ${OUT_DIR} USE_SOURCE_PERMISSIONS)

   FOREACH(PROTO_FILE ${PROTO_FILES})
      GET_FILENAME_COMPONENT(PROTO_NAME "${PROTO_FILE}" NAME_WE)

      SET(PROTO_SOURCE_FILE "${OUT_DIR}/${PROTO_NAME}.capnp.c++")
      SET(PROTO_HEADER_FILE "${OUT_DIR}/${PROTO_NAME}.capnp.h")

      SET(PROTO_SOURCE_FILES ${PROTO_SOURCE_FILES} ${PROTO_SOURCE_FILE})
      SET(PROTO_HEADER_FILES ${PROTO_HEADER_FILES} ${PROTO_HEADER_FILE})
      MESSAGE("Compiling ${PROTO_FILE}...")

      ADD_CUSTOM_COMMAND(OUTPUT ${PROTO_SOURCE_FILE}
                         OUTPUT ${PROTO_HEADER_FILE}
                         DEPENDS ${PROTO_FILE}
         COMMAND ${CAPN_BIN} --verbose compile --src-prefix=${IN_DIR} -I${CAPN_IMPORT} -I${IN_DIR} -oc++:${OUT_DIR} ${PROTO_FILE}
      )
   ENDFOREACH(PROTO_FILE)

   SET(GENERATED_SOURCE_FILES ${GENERATED_SOURCE_FILES} ${PROTO_SOURCE_FILES} PARENT_SCOPE)
   SET(GENERATED_HEADER_FILES ${GENERATED_HEADER_FILES} ${PROTO_HEADER_FILES} PARENT_SCOPE)

#   FILE(REMOVE ${IN_DIR}/${CAPN_CPP_COMPILER_PLUGIN_NAME})  #plugin binary needs to be kept until compile time

  SET(PROTO_SOURCES ${PROTO_SOURCE_FILES} ${PROTO_HEADER_FILES})

   LIST (APPEND SOURCES
#      ${CPP_FOR_SWIG_ROOT}/BDM_mainthread.cpp
#      ${CPP_FOR_SWIG_ROOT}/BDM_Server.cpp
      ${CPP_FOR_SWIG_ROOT}/Node/BitcoinP2P.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/Blockchain.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockchainScanner.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockchainScanner_Super.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockDataMap.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockDataViewer.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockObj.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/BlockUtils.cpp
      ${CPP_FOR_SWIG_ROOT}/BtcWallet.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/DatabaseBuilder.cpp
      ${CPP_FOR_SWIG_ROOT}/Ledgers/HistoryPager.cpp
      ${CPP_FOR_SWIG_ROOT}/Ledgers/LedgerEntry.cpp
      ${CPP_FOR_SWIG_ROOT}/Node/nodeRPC.cpp
      ${CPP_FOR_SWIG_ROOT}/Progress.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/ScrAddrFilter.cpp
      ${CPP_FOR_SWIG_ROOT}/ScrAddrObj.cpp
      ${CPP_FOR_SWIG_ROOT}/Server.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/StoredBlockObj.cpp
      ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/txio.cpp
      ${CPP_FOR_SWIG_ROOT}/ZeroConf/Utils.cpp
#      ${CPP_FOR_SWIG_ROOT}/gtest/NodeUnitTest.cpp
   )

IF (WIN32)
   LIST(APPEND SOURCES ${CPP_FOR_SWIG_ROOT}/Network/SocketService_win32.cpp)
ELSE (WIN32)
   LIST(APPEND SOURCES ${CPP_FOR_SWIG_ROOT}/Network/SocketService_unix.cpp)
ENDIF (WIN32)

LIST (APPEND SOURCES ${CHACHA20POLY1305_SOURCES})

SET (HEADERS
   ${CPP_FOR_SWIG_ROOT}/Wallets/Addresses.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/AssetEncryption.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/Assets.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/Accounts/MetaAccounts.h
   ${CPP_FOR_SWIG_ROOT}/AsyncClient.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/AuthorizedPeers.h
#   ${CPP_FOR_SWIG_ROOT}/BDVCodec.h
   ${CPP_FOR_SWIG_ROOT}/Utils/BinaryData.h
   ${CPP_FOR_SWIG_ROOT}/Utils/BIP150_151.h
   ${CPP_FOR_SWIG_ROOT}/Utils/BIP15x_Handshake.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/BIP32_Node.h
   ${CPP_FOR_SWIG_ROOT}/Utils/BitcoinSettings.h
   ${CPP_FOR_SWIG_ROOT}/Utils/BtcUtils.h
   ${CPP_FOR_SWIG_ROOT}/Signer/CoinSelection.h
   ${CPP_FOR_SWIG_ROOT}/Utils/DBUtils.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/DecryptedDataContainer.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/DerivationScheme.h
#   ${CPP_FOR_SWIG_ROOT}/EncryptionUtils.h
   ${CPP_FOR_SWIG_ROOT}/Utils/HttpMessage.h
   ${CPP_FOR_SWIG_ROOT}/Utils/JSON_codec.h
   ${CPP_FOR_SWIG_ROOT}/BlockchainDatabase/lmdb_wrapper.h
   ${CPP_FOR_SWIG_ROOT}/Utils/ReentrantLock.h
   ${CPP_FOR_SWIG_ROOT}/Signer/ResolverFeed.h
   ${CPP_FOR_SWIG_ROOT}/Signer/Script.h
   ${CPP_FOR_SWIG_ROOT}/Signer/ScriptRecipient.h
   ${CPP_FOR_SWIG_ROOT}/Signer/ScriptSpender.h
   ${CPP_FOR_SWIG_ROOT}/Utils/SecureBinaryData.h
   ${CPP_FOR_SWIG_ROOT}/Signer/Signer.h
   ${CPP_FOR_SWIG_ROOT}/Network/SocketObject.h
   ${CPP_FOR_SWIG_ROOT}/Network/SocketService.h
   ${CPP_FOR_SWIG_ROOT}/Network/StringSockets.h
   ${CPP_FOR_SWIG_ROOT}/TerminalPassphrasePrompt.h
   ${CPP_FOR_SWIG_ROOT}/Signer/Transactions.h
   ${CPP_FOR_SWIG_ROOT}/TxClasses.h
   ${CPP_FOR_SWIG_ROOT}/Signer/TxEvalState.h
   ${CPP_FOR_SWIG_ROOT}/Utils/UniversalTimer.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/GetPassphrase.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/WalletFileInterface.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/WalletHeader.h
   ${CPP_FOR_SWIG_ROOT}/Wallets/Wallets.h
   ${CPP_FOR_SWIG_ROOT}/Network/WebSocketClient.h
   ${CPP_FOR_SWIG_ROOT}/Network/WebSocketMessage.h
#   ${CPP_FOR_SWIG_ROOT}/ZeroConfNotifications.h
   ${LMDB_DIR}/lmdb.h
   ${LMDB_DIR}/midl.h
   ${CPP_FOR_SWIG_ROOT}/lmdbpp/lmdbpp.h
   )

ADD_LIBRARY(${ARMORY_LIB}
   ${SOURCES} ${HEADERS} ${PROTO_SOURCES}
   ${CRYPTOPP_EXTRA_SOURCES} ${CRYPTOPP_EXTRA_HEADERS}
   ${OS_SPECIFIC_SOURCES} ${OS_SPECIFIC_HEADERS})

TARGET_LINK_LIBRARIES(${ARMORY_LIB}
   ${WS_LIB}
   ${LIBBTC_LIB}
)

IF(NOT WIN32)
   SET(ARMORYDB_SOURCES)
   SET(ARMORYDB_HEADERS)
ENDIF(NOT WIN32)

TARGET_INCLUDE_DIRECTORIES(${ARMORY_LIB}
   PUBLIC ${CPP_FOR_SWIG_ROOT}
   PUBLIC ${CPP_FOR_SWIG_ROOT}/Wallets
   PUBLIC ${CPP_FOR_SWIG_ROOT}/Signer
   PUBLIC ${CPP_FOR_SWIG_ROOT}/hkdf
)
