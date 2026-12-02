#include "arp/core/sealed_blob.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QMessageAuthenticationCode>
#include <QtCore/QRandomGenerator>
#include <QtCore/QtEndian>

#include <cstring>

namespace arp {
namespace core {

namespace {

const int kSaltBytes = 16;
const int kNonceBytes = 12;
const int kKeyBytes = 32;

inline quint32 rotl32(quint32 v, int shift)
{
    return (v << shift) | (v >> (32 - shift));
}

inline void quarterRound(quint32& a, quint32& b, quint32& c, quint32& d)
{
    a += b;
    d ^= a;
    d = rotl32(d, 16);
    c += d;
    b ^= c;
    b = rotl32(b, 12);
    a += b;
    d ^= a;
    d = rotl32(d, 8);
    c += d;
    b ^= c;
    b = rotl32(b, 7);
}

quint32 loadLe32(const uchar* p)
{
    return static_cast<quint32>(p[0]) | (static_cast<quint32>(p[1]) << 8)
           | (static_cast<quint32>(p[2]) << 16) | (static_cast<quint32>(p[3]) << 24);
}

void storeLe32(quint32 v, uchar* p)
{
    p[0] = static_cast<uchar>(v & 0xFFu);
    p[1] = static_cast<uchar>((v >> 8) & 0xFFu);
    p[2] = static_cast<uchar>((v >> 16) & 0xFFu);
    p[3] = static_cast<uchar>((v >> 24) & 0xFFu);
}

void chacha20Block(const quint32 state[16], uchar out[64])
{
    quint32 x[16];
    std::memcpy(x, state, sizeof(x));
    for (int i = 0; i < 10; ++i) {
        quarterRound(x[0], x[4], x[8], x[12]);
        quarterRound(x[1], x[5], x[9], x[13]);
        quarterRound(x[2], x[6], x[10], x[14]);
        quarterRound(x[3], x[7], x[11], x[15]);
        quarterRound(x[0], x[5], x[10], x[15]);
        quarterRound(x[1], x[6], x[11], x[12]);
        quarterRound(x[2], x[7], x[8], x[13]);
        quarterRound(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; ++i) {
        storeLe32(x[i] + state[i], out + i * 4);
    }
}

bool constantTimeEquals(const uchar* a, const uchar* b, int len)
{
    uchar diff = 0u;
    for (int i = 0; i < len; ++i) {
        diff = static_cast<uchar>(diff | static_cast<uchar>(a[i] ^ b[i]));
    }
    return diff == 0u;
}

void fillCryptoRandom(uchar* dst, int len)
{
    QRandomGenerator* rng = QRandomGenerator::system();
    int offset = 0;
    while (offset < len) {
        const quint32 word = rng->generate();
        const int take = (len - offset < 4) ? (len - offset) : 4;
        std::memcpy(dst + offset, &word, static_cast<std::size_t>(take));
        offset += take;
    }
}

// 内置封装域派生材料（非用户口令）：未配置站内密钥时仍保持二进制密文与完整性校验，
// 生产现场应通过环境变量配置站内密钥以获得抗源码暴露的密码学不可伪造保护。
QByteArray builtinDomainMaterial(const QByteArray& magic)
{
    static const uchar kDomainConst[32] = {
        0x73u, 0xA9u, 0x4Cu, 0x1Eu, 0xD2u, 0x8Bu, 0x56u, 0xF0u,
        0x29u, 0xC4u, 0x67u, 0x3Du, 0xE5u, 0x18u, 0x9Au, 0x41u,
        0xB6u, 0x0Fu, 0x82u, 0x5Du, 0xCEu, 0x74u, 0x23u, 0xA8u,
        0x91u, 0x36u, 0xEBu, 0x4Fu, 0x62u, 0xD7u, 0x0Cu, 0x5Au
    };
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData("arp3000.sealed.builtin.v2", 25);
    h.addData(magic);
    h.addData(reinterpret_cast<const char*>(kDomainConst), static_cast<int>(sizeof(kDomainConst)));
    return h.result();
}

// RFC 5869 HKDF-SHA256：从输入密钥材料与每文件随机盐派生独立的加密密钥与 MAC 密钥。
void deriveSubkeys(const QByteArray& magic,
                   const QByteArray& ikm,
                   const QByteArray& salt,
                   bool siteKeyed,
                   QByteArray* encKeyOut,
                   QByteArray* macKeyOut)
{
    const QByteArray prk =
        QMessageAuthenticationCode::hash(ikm, salt, QCryptographicHash::Sha256);

    QByteArray encInfo;
    encInfo.reserve(magic.size() + 16);
    encInfo.append(magic);
    encInfo.append(siteKeyed ? "|site|enc|v2" : "|seal|enc|v2", 12);
    encInfo.append(static_cast<char>(0x01));
    *encKeyOut = QMessageAuthenticationCode::hash(encInfo, prk, QCryptographicHash::Sha256);

    QByteArray macInfo;
    macInfo.reserve(magic.size() + 16);
    macInfo.append(magic);
    macInfo.append(siteKeyed ? "|site|mac|v2" : "|seal|mac|v2", 12);
    macInfo.append(static_cast<char>(0x01));
    *macKeyOut = QMessageAuthenticationCode::hash(macInfo, prk, QCryptographicHash::Sha256);
}

void wipeBytes(QByteArray* buf)
{
    if (buf == nullptr || buf->isEmpty()) {
        return;
    }
    volatile char* p = buf->data();
    const int n = buf->size();
    for (int i = 0; i < n; ++i) {
        p[i] = 0;
    }
    buf->clear();
}

}  // namespace

QByteArray chacha20Xor(const QByteArray& key,
                       const QByteArray& nonce,
                       quint32 initialCounter,
                       const QByteArray& input)
{
    if (key.size() != kKeyBytes || nonce.size() != kNonceBytes) {
        return QByteArray();
    }
    if (input.isEmpty()) {
        return QByteArray();
    }
    quint32 state[16];
    state[0] = 0x61707865u;
    state[1] = 0x3320646eu;
    state[2] = 0x79622d32u;
    state[3] = 0x6b206574u;
    const uchar* keyPtr = reinterpret_cast<const uchar*>(key.constData());
    for (int i = 0; i < 8; ++i) {
        state[4 + i] = loadLe32(keyPtr + i * 4);
    }
    state[12] = initialCounter;
    const uchar* noncePtr = reinterpret_cast<const uchar*>(nonce.constData());
    state[13] = loadLe32(noncePtr);
    state[14] = loadLe32(noncePtr + 4);
    state[15] = loadLe32(noncePtr + 8);

    QByteArray out(input.size(), Qt::Uninitialized);
    const uchar* src = reinterpret_cast<const uchar*>(input.constData());
    uchar* dst = reinterpret_cast<uchar*>(out.data());
    uchar block[64];
    int offset = 0;
    const int total = input.size();
    while (offset < total) {
        chacha20Block(state, block);
        state[12] += 1u;
        const int chunk = (total - offset < 64) ? (total - offset) : 64;
        for (int i = 0; i < chunk; ++i) {
            dst[offset + i] = static_cast<uchar>(src[offset + i] ^ block[i]);
        }
        offset += chunk;
    }
    std::memset(block, 0, sizeof(block));
    std::memset(state, 0, sizeof(state));
    return out;
}

bool sealBlob(const QByteArray& magic,
              const QByteArray& plaintext,
              const QByteArray& siteSecret,
              bool requireSiteKey,
              QByteArray* outSealed,
              QString* error)
{
    if (outSealed == nullptr) {
        return false;
    }
    if (magic.size() != kSealedMagicBytes) {
        if (error != nullptr) {
            *error = QStringLiteral("封装魔数长度必须为 8 字节");
        }
        return false;
    }
    if (static_cast<quint64>(plaintext.size()) > static_cast<quint64>(kSealedMaxPlainBytes)) {
        if (error != nullptr) {
            *error = QStringLiteral("待封装二进制载荷超过上限（%1 字节）").arg(plaintext.size());
        }
        return false;
    }
    const bool useSiteKey = !siteSecret.isEmpty();
    if (requireSiteKey && !useSiteKey) {
        if (error != nullptr) {
            *error = QStringLiteral("已要求启用站内密钥保护，但未提供有效密钥");
        }
        return false;
    }

    const QByteArray compressed = qCompress(plaintext, 6);
    if (compressed.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制载荷压缩失败");
        }
        return false;
    }

    QByteArray salt(kSaltBytes, Qt::Uninitialized);
    QByteArray nonce(kNonceBytes, Qt::Uninitialized);
    fillCryptoRandom(reinterpret_cast<uchar*>(salt.data()), kSaltBytes);
    fillCryptoRandom(reinterpret_cast<uchar*>(nonce.data()), kNonceBytes);

    QByteArray ikm = useSiteKey ? siteSecret : builtinDomainMaterial(magic);
    QByteArray encKey;
    QByteArray macKey;
    deriveSubkeys(magic, ikm, salt, useSiteKey, &encKey, &macKey);
    wipeBytes(&ikm);

    const QByteArray ciphertext = chacha20Xor(encKey, nonce, 1u, compressed);
    wipeBytes(&encKey);
    if (ciphertext.size() != compressed.size()) {
        wipeBytes(&macKey);
        if (error != nullptr) {
            *error = QStringLiteral("二进制载荷加密失败");
        }
        return false;
    }

    const quint8 flags = static_cast<quint8>(
        kSealFlagCompressed | (useSiteKey ? kSealFlagSiteKey : 0u));
    const int signedLen = kSealedHeaderBytes + ciphertext.size();
    QByteArray out(signedLen + kSealedMacBytes, Qt::Uninitialized);
    uchar* p = reinterpret_cast<uchar*>(out.data());
    std::memcpy(p, magic.constData(), kSealedMagicBytes);
    p[8] = kSealedEnvelopeVersion;
    p[9] = flags;
    p[10] = 0u;
    p[11] = 0u;
    qToBigEndian<quint32>(static_cast<quint32>(ciphertext.size()), p + 12);
    std::memcpy(p + 16, salt.constData(), kSaltBytes);
    std::memcpy(p + 32, nonce.constData(), kNonceBytes);
    qToBigEndian<quint32>(static_cast<quint32>(plaintext.size()), p + 44);
    std::memcpy(p + kSealedHeaderBytes, ciphertext.constData(),
                static_cast<std::size_t>(ciphertext.size()));

    const QByteArray mac = QMessageAuthenticationCode::hash(
        QByteArray::fromRawData(out.constData(), signedLen), macKey, QCryptographicHash::Sha256);
    wipeBytes(&macKey);
    if (mac.size() != kSealedMacBytes) {
        if (error != nullptr) {
            *error = QStringLiteral("计算 HMAC-SHA256 认证码失败");
        }
        return false;
    }
    std::memcpy(p + signedLen, mac.constData(), kSealedMacBytes);
    *outSealed = out;
    return true;
}

bool unsealBlob(const QByteArray& magic,
                const QByteArray& sealedBytes,
                const QByteArray& siteSecret,
                bool requireSiteKey,
                QByteArray* outPlaintext,
                SealInfo* outInfo,
                QString* error)
{
    if (outPlaintext == nullptr) {
        return false;
    }
    if (magic.size() != kSealedMagicBytes) {
        if (error != nullptr) {
            *error = QStringLiteral("预期封装魔数长度必须为 8 字节");
        }
        return false;
    }
    if (sealedBytes.size() < kSealedHeaderBytes + kSealedMacBytes) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包长度不足或已被截断");
        }
        return false;
    }

    const uchar* p = reinterpret_cast<const uchar*>(sealedBytes.constData());
    if (std::memcmp(p, magic.constData(), kSealedMagicBytes) != 0) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包魔数无效（非受保护的二进制格式）");
        }
        return false;
    }
    const quint8 version = p[8];
    if (version != kSealedEnvelopeVersion) {
        if (error != nullptr) {
            *error = QStringLiteral("不支持的二进制封装版本：%1").arg(static_cast<int>(version));
        }
        return false;
    }
    const quint8 flags = p[9];
    const quint8 allowedFlags = static_cast<quint8>(kSealFlagCompressed | kSealFlagSiteKey);
    if ((flags & static_cast<quint8>(~allowedFlags)) != 0u || (flags & kSealFlagCompressed) == 0u) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包标志位非法或已被篡改");
        }
        return false;
    }
    if (p[10] != 0u || p[11] != 0u) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包保留头字段非法或已被篡改");
        }
        return false;
    }

    const quint32 cipherLen = qFromBigEndian<quint32>(p + 12);
    if (cipherLen == 0u || cipherLen > kSealedMaxPlainBytes + 65536u) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包密文长度字段非法");
        }
        return false;
    }
    const quint64 expectedTotal = static_cast<quint64>(kSealedHeaderBytes)
                                  + static_cast<quint64>(cipherLen)
                                  + static_cast<quint64>(kSealedMacBytes);
    if (static_cast<quint64>(sealedBytes.size()) != expectedTotal) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包长度字段不匹配或存在截断/附加数据");
        }
        return false;
    }

    const quint32 plainLen = qFromBigEndian<quint32>(p + 44);
    if (plainLen > kSealedMaxPlainBytes) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包载荷长度超限（%1 字节）").arg(plainLen);
        }
        return false;
    }

    const bool blobSiteKeyed = (flags & kSealFlagSiteKey) != 0u;
    const bool hasSiteSecret = !siteSecret.isEmpty();
    if (blobSiteKeyed && !hasSiteSecret) {
        if (error != nullptr) {
            *error = QStringLiteral("配置包已启用站内密钥保护，当前运行环境未提供匹配密钥");
        }
        return false;
    }
    if (!blobSiteKeyed && (hasSiteSecret || requireSiteKey)) {
        if (error != nullptr) {
            *error = QStringLiteral("配置包未使用站内密钥签名，已按防降级策略拒绝加载");
        }
        return false;
    }

    const QByteArray salt(reinterpret_cast<const char*>(p + 16), kSaltBytes);
    const QByteArray nonce(reinterpret_cast<const char*>(p + 32), kNonceBytes);
    QByteArray ikm = blobSiteKeyed ? siteSecret : builtinDomainMaterial(magic);
    QByteArray encKey;
    QByteArray macKey;
    deriveSubkeys(magic, ikm, salt, blobSiteKeyed, &encKey, &macKey);
    wipeBytes(&ikm);

    // Encrypt-then-MAC：在解密和解压任何字节之前，先执行常量时间 HMAC-SHA256 校验。
    const int signedLen = kSealedHeaderBytes + static_cast<int>(cipherLen);
    const QByteArray expectedMac = QMessageAuthenticationCode::hash(
        QByteArray::fromRawData(sealedBytes.constData(), signedLen), macKey,
        QCryptographicHash::Sha256);
    wipeBytes(&macKey);
    if (expectedMac.size() != kSealedMacBytes
        || !constantTimeEquals(reinterpret_cast<const uchar*>(expectedMac.constData()),
                               p + signedLen, kSealedMacBytes)) {
        wipeBytes(&encKey);
        if (error != nullptr) {
            *error = blobSiteKeyed
                         ? QStringLiteral("二进制配置包 HMAC-SHA256 校验失败（文件已被篡改或站内密钥不匹配）")
                         : QStringLiteral("二进制配置包 HMAC-SHA256 校验失败（文件已被篡改或损坏）");
        }
        return false;
    }

    const QByteArray ciphertext =
        QByteArray::fromRawData(reinterpret_cast<const char*>(p + kSealedHeaderBytes),
                                static_cast<int>(cipherLen));
    const QByteArray compressed = chacha20Xor(encKey, nonce, 1u, ciphertext);
    wipeBytes(&encKey);

    if (compressed.size() < 4) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包压缩头损坏");
        }
        return false;
    }
    const quint32 qCompressPlainLen =
        qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(compressed.constData()));
    if (qCompressPlainLen != plainLen) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包明文长度校验不一致");
        }
        return false;
    }

    const QByteArray plain = qUncompress(compressed);
    if (static_cast<quint32>(plain.size()) != plainLen || (plainLen > 0u && plain.isEmpty())) {
        if (error != nullptr) {
            *error = QStringLiteral("二进制配置包解压失败或数据损坏");
        }
        return false;
    }

    *outPlaintext = plain;
    if (outInfo != nullptr) {
        outInfo->version = version;
        outInfo->flags = flags;
        outInfo->siteKeyProtected = blobSiteKeyed;
        outInfo->plainSize = plainLen;
        outInfo->cipherSize = cipherLen;
    }
    return true;
}

}  // namespace core
}  // namespace arp
