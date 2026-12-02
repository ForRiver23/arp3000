// 不可读、防篡改的认证加密二进制封装（SealedBlob）。
//
// 外层二进制格式（全部多字节字段按大端编码）：
//   [0..7]     8B  域魔数（由调用方指定，如 "ARPFEP2\0"）
//   [8]        1B  封装版本（固定 2）
//   [9]        1B  标志位：bit0=zlib 压缩（固定 1），bit1=启用站内密钥（kSealFlagSiteKey）
//   [10..11]   2B  保留位（固定 0）
//   [12..15]   4B  密文长度 N（uint32）
//   [16..31]  16B  每次封装随机生成的盐值（系统密码学随机源）
//   [32..43]  12B  每次封装随机生成的 ChaCha20 96 位 Nonce
//   [44..47]   4B  解压前明文二进制长度（uint32，用于防解压内存放大与还原校验）
//   [48..48+N-1]   ChaCha20(RFC 8439, counter=1) 加密后的 zlib 压缩二进制载荷
//   [48+N..79+N]   32B HMAC-SHA256 认证码（覆盖 [0..48+N-1] 全部头与密文，Encrypt-then-MAC）
//
// 密钥派生：使用 HKDF-SHA256(salt, IKM) 派生完全独立的 32B 加密密钥与 32B 认证密钥。
// 防降级规则：
//   - 当验证侧提供了站内密钥或设置 requireSiteKey=true 时，拒绝未带 kSealFlagSiteKey 的包；
//   - 当包带 kSealFlagSiteKey 时，未提供匹配站内密钥的验证侧直接拒绝。

#ifndef ARP_CORE_SEALED_BLOB_H
#define ARP_CORE_SEALED_BLOB_H

#include "arp/core/export.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtGlobal>

namespace arp {
namespace core {

const int kSealedMagicBytes = 8;
const int kSealedHeaderBytes = 48;
const int kSealedMacBytes = 32;
const quint8 kSealedEnvelopeVersion = 2u;
const quint8 kSealFlagCompressed = 0x01u;
const quint8 kSealFlagSiteKey = 0x02u;
const quint32 kSealedMaxPlainBytes = 64u * 1024u * 1024u;

struct ARP_CORE_RUNTIME_EXPORT SealInfo {
    quint8 version;
    quint8 flags;
    bool siteKeyProtected;
    quint32 plainSize;
    quint32 cipherSize;

    SealInfo()
        : version(0)
        , flags(0)
        , siteKeyProtected(false)
        , plainSize(0)
        , cipherSize(0)
    {
    }
};

// RFC 8439 ChaCha20 流加密/解密异或原语（key 须为 32 字节，nonce 须为 12 字节）。
// 公开给自检直接验证 RFC 8439 标准测试向量。
ARP_CORE_RUNTIME_EXPORT QByteArray chacha20Xor(const QByteArray& key,
                                               const QByteArray& nonce,
                                               quint32 initialCounter,
                                               const QByteArray& input);

// 将二进制明文载荷压缩、加密并附加 Encrypt-then-MAC 认证码。
ARP_CORE_RUNTIME_EXPORT bool sealBlob(const QByteArray& magic,
                                      const QByteArray& plaintext,
                                      const QByteArray& siteSecret,
                                      bool requireSiteKey,
                                      QByteArray* outSealed,
                                      QString* error);

// 校验魔数、版本、防降级策略与常量时间 HMAC-SHA256，验证通过后再解密并解压。
ARP_CORE_RUNTIME_EXPORT bool unsealBlob(const QByteArray& magic,
                                        const QByteArray& sealedBytes,
                                        const QByteArray& siteSecret,
                                        bool requireSiteKey,
                                        QByteArray* outPlaintext,
                                        SealInfo* outInfo,
                                        QString* error);

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_SEALED_BLOB_H
