// arp_core_sealed_blob_check：验证 RFC 8439 ChaCha20、HKDF+Encrypt-then-MAC 二进制封装、
// 抗篡改、防降级攻击以及大端 BinaryWriter / BinaryReader 边界防护。

#include "arp/core/binary_codec.h"
#include "arp/core/sealed_blob.h"
#include "arp/core/text.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

const char kProgramName[] = "arp_core_sealed_blob_check";

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char* name)
{
    ++g_checks;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        ++g_failed;
    }
}

void expectEq(long long actual, long long expected, const char* name)
{
    ++g_checks;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        ++g_failed;
    }
}

void checkRfc8439Vector()
{
    // RFC 8439 Section 2.4.2 Test Vector (spans 2 blocks: counter=1 and counter=2).
    const QByteArray key = QByteArray::fromHex(
        "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const QByteArray nonce = QByteArray::fromHex("000000000000004a00000000");
    const QByteArray plaintext(
        "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for "
        "the future, sunscreen would be it.");
    const QByteArray expectedCipher = QByteArray::fromHex(
        "6e2e359a2568f98041ba0728dd0d6981"
        "e97e7aec1d4360c20a27afccfd9fae0b"
        "f91b65c5524733ab8f593dabcd62b357"
        "1639d624e65152ab8f530c359f0861d8"
        "07ca0dbf500d6a6156a38e088a22b65e"
        "52bc514d16ccf806818ce91ab7793736"
        "5af90bbf74a35be6b40b8eedf2785e42"
        "874d");

    const QByteArray actualCipher = arp::core::chacha20Xor(key, nonce, 1u, plaintext);
    expectTrue(actualCipher == expectedCipher, "chacha20_rfc8439_encrypt");
    const QByteArray decrypted = arp::core::chacha20Xor(key, nonce, 1u, actualCipher);
    expectTrue(decrypted == plaintext, "chacha20_rfc8439_decrypt");
}

void checkSealAndTamper()
{
    const QByteArray magic("ARPTEST\0", 8);
    const QByteArray otherMagic("ARPDIFF\0", 8);
    const QByteArray plain =
        QByteArray("secret-ip=192.0.2.10;unit=1号逆变器;point=10101;") + QByteArray(512, 'Z');

    // 1. 内置封装往返 + 随机密文（IND-CPA）+ 不暴露明文或 zlib 头。
    QByteArray sealed1;
    QByteArray sealed2;
    QString err;
    expectTrue(arp::core::sealBlob(magic, plain, QByteArray(), false, &sealed1, &err),
               "seal_builtin_1");
    expectTrue(arp::core::sealBlob(magic, plain, QByteArray(), false, &sealed2, &err),
               "seal_builtin_2");
    expectTrue(sealed1 != sealed2, "seal_randomized_ciphertext");
    expectTrue(!sealed1.contains("secret-ip"), "seal_no_plaintext_ip");
    expectTrue(!sealed1.contains("192.0.2.10"), "seal_no_plaintext_addr");
    expectTrue(!sealed1.contains("1号逆变器"), "seal_no_plaintext_utf8");

    QByteArray outPlain;
    arp::core::SealInfo info;
    expectTrue(arp::core::unsealBlob(magic, sealed1, QByteArray(), false, &outPlain, &info, &err),
               "unseal_builtin_ok");
    expectTrue(outPlain == plain, "unseal_builtin_payload_match");
    expectTrue(!info.siteKeyProtected, "unseal_builtin_flag_false");
    expectEq(info.plainSize, plain.size(), "unseal_builtin_plain_size");

    // 2. 魔数不匹配、截断、末尾追加垃圾字节全部拒绝。
    expectTrue(!arp::core::unsealBlob(otherMagic, sealed1, QByteArray(), false, &outPlain, nullptr,
                                      &err),
               "unseal_wrong_magic_rejected");
    expectTrue(!arp::core::unsealBlob(magic, sealed1.left(sealed1.size() - 1), QByteArray(), false,
                                      &outPlain, nullptr, &err),
               "unseal_truncated_rejected");
    expectTrue(!arp::core::unsealBlob(magic, sealed1 + QByteArray(1, '\0'), QByteArray(), false,
                                      &outPlain, nullptr, &err),
               "unseal_trailing_garbage_rejected");

    // 3. 逐区单比特篡改（版本、标志、保留位、长度、盐、Nonce、明文长度、密文首/中/尾、MAC）均被拒。
    const int offsets[] = {
        8, 9, 10, 15, 16, 31, 32, 43, 47,
        arp::core::kSealedHeaderBytes,
        arp::core::kSealedHeaderBytes + (sealed1.size() - arp::core::kSealedHeaderBytes
                                         - arp::core::kSealedMacBytes) / 2,
        sealed1.size() - arp::core::kSealedMacBytes - 1,
        sealed1.size() - arp::core::kSealedMacBytes,
        sealed1.size() - 1
    };
    const int numOffsets = static_cast<int>(sizeof(offsets) / sizeof(offsets[0]));
    for (int i = 0; i < numOffsets; ++i) {
        QByteArray bad = sealed1;
        bad[offsets[i]] = static_cast<char>(bad[offsets[i]] ^ 0x01);
        expectTrue(!arp::core::unsealBlob(magic, bad, QByteArray(), false, &outPlain, nullptr,
                                          &err),
                   "unseal_single_bit_tamper_rejected");
    }

    // 4. 站内密钥保护、错密钥拒绝、无密钥拒绝、防降级拒绝、requireSiteKey 强制拒绝。
    const QByteArray siteSecret("unit-test-site-secret-material-2026");
    const QByteArray wrongSecret("unit-test-wrong-secret-material-2026");
    QByteArray keyedSealed;
    expectTrue(!arp::core::sealBlob(magic, plain, QByteArray(), true, &keyedSealed, &err),
               "seal_require_key_without_secret_rejected");
    expectTrue(arp::core::sealBlob(magic, plain, siteSecret, true, &keyedSealed, &err),
               "seal_site_key_ok");
    expectTrue(arp::core::unsealBlob(magic, keyedSealed, siteSecret, true, &outPlain, &info, &err),
               "unseal_site_key_ok");
    expectTrue(outPlain == plain, "unseal_site_key_match");
    expectTrue(info.siteKeyProtected, "unseal_site_key_flag_true");
    expectTrue(!arp::core::unsealBlob(magic, keyedSealed, wrongSecret, false, &outPlain, nullptr,
                                      &err),
               "unseal_wrong_site_key_rejected");
    expectTrue(!arp::core::unsealBlob(magic, keyedSealed, QByteArray(), false, &outPlain, nullptr,
                                      &err),
               "unseal_missing_site_key_rejected");
    // 防降级：当验证侧配置了站内密钥或 requireSiteKey=true 时，内置封装包必须被拒。
    expectTrue(!arp::core::unsealBlob(magic, sealed1, siteSecret, false, &outPlain, nullptr, &err),
               "unseal_downgrade_with_secret_rejected");
    expectTrue(!arp::core::unsealBlob(magic, sealed1, QByteArray(), true, &outPlain, nullptr, &err),
               "unseal_downgrade_with_require_rejected");
}

void checkBinaryCodec()
{
    arp::core::BinaryWriter w;
    w.writeBool(true);
    w.writeBool(false);
    w.writeU8(0xABu);
    w.writeU16(0x1234u);
    w.writeI32(-123456);
    w.writeU32(0xCAFEBABEu);
    w.writeI64(-987654321012345LL);
    w.writeU64(0x1122334455667788ULL);
    w.writeDouble(3.14159265358979323846);
    w.writeString(QStringLiteral("1号逆变器有功功率"));
    w.writeStringList(QStringList() << QStringLiteral("A") << QStringLiteral("测试规则"));

    arp::core::BinaryReader r(w.bytes());
    bool b1 = false;
    bool b2 = true;
    quint8 u8 = 0;
    quint16 u16 = 0;
    qint32 i32 = 0;
    quint32 u32 = 0;
    qint64 i64 = 0;
    quint64 u64 = 0;
    double dbl = 0.0;
    QString str;
    QStringList list;
    expectTrue(r.readBool(&b1) && b1, "codec_bool_true");
    expectTrue(r.readBool(&b2) && !b2, "codec_bool_false");
    expectTrue(r.readU8(&u8) && u8 == 0xABu, "codec_u8");
    expectTrue(r.readU16(&u16) && u16 == 0x1234u, "codec_u16");
    expectTrue(r.readI32(&i32) && i32 == -123456, "codec_i32");
    expectTrue(r.readU32(&u32) && u32 == 0xCAFEBABEu, "codec_u32");
    expectTrue(r.readI64(&i64) && i64 == -987654321012345LL, "codec_i64");
    expectTrue(r.readU64(&u64) && u64 == 0x1122334455667788ULL, "codec_u64");
    expectTrue(r.readDouble(&dbl) && std::fabs(dbl - 3.14159265358979323846) == 0.0,
               "codec_double_exact");
    expectTrue(r.readString(&str) && str == QStringLiteral("1号逆变器有功功率"), "codec_utf8_str");
    expectTrue(r.readStringList(&list) && list.size() == 2
                   && list.at(1) == QStringLiteral("测试规则"),
               "codec_string_list");
    expectTrue(r.atEnd(), "codec_at_end");

    // 畸形输入防护：非法 bool 值、超大 count/length 必须拒绝而不分配巨额内存。
    arp::core::BinaryReader badBool(QByteArray(1, '\x02'));
    bool bv = false;
    expectTrue(!badBool.readBool(&bv) && !badBool.ok(), "codec_bad_bool_rejected");

    arp::core::BinaryWriter hugeLen;
    hugeLen.writeU32(0x7FFFFFFFu);
    arp::core::BinaryReader badLen(hugeLen.bytes());
    QString dummy;
    expectTrue(!badLen.readString(&dummy) && !badLen.ok(), "codec_huge_len_rejected");

    arp::core::BinaryReader badCount(hugeLen.bytes());
    quint32 cnt = 0;
    expectTrue(!badCount.readCount(1000000u, 4, &cnt) && !badCount.ok(), "codec_huge_count_rejected");
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("用法：arp_core_sealed_blob_check\n");
            return 0;
        }
        if (std::strcmp(argv[i], "--version") == 0) {
            std::printf("arp_core_sealed_blob_check 1.0\n");
            return 0;
        }
    }

    checkRfc8439Vector();
    checkSealAndTamper();
    checkBinaryCodec();

    std::printf("%s: %d checks, %d failed\n", kProgramName, g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
