#ifndef ARP_AGVC_AGVC_PACKAGE_H
#define ARP_AGVC_AGVC_PACKAGE_H

#include "arp/agvc/agvc_types.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace agvc {

// 策略包与运行态快照的加密二进制编解码（ARPCTL2\0 / ARPRST2\0，复用 arp::core::SealedBlob）：
//   - 与 .arpfep 采用同一套纯二进制紧凑结构 + zlib + RFC 8439 ChaCha20 +
//     Encrypt-then-MAC HMAC-SHA256 封装，彻底无明文 JSON/INI，防止人工篡改与降级；
//   - 密钥从环境变量读取：优先 ARP_AGVC_KEY，其次 ARP_FEP_KEY，最后 ARP_NETBUS_SECRET；
//   - 可选设置 ARP_AGVC_REQUIRE_KEY=1（或 ARP_FEP_REQUIRE_KEY=1）强制要求站内密钥。
class AgvcPackageCodec {
public:
    static QByteArray envSecret();
    static bool envRequireSiteKey();

    static quint32 computeCrc32(const QByteArray& bytes);
    static quint32 computePackageCrc32(const ObjectPackage& pkg, QString* sha256Hex = nullptr);

    static bool encodePackage(const ObjectPackage& pkg, QByteArray* outBytes,
                              quint32* crc32Out = nullptr, QString* sha256Hex = nullptr,
                              QString* error = nullptr);
    static bool encodePackageWithSecret(const ObjectPackage& pkg, const QByteArray& secret,
                                        bool requireSiteKey, QByteArray* outBytes,
                                        quint32* crc32Out = nullptr, QString* sha256Hex = nullptr,
                                        QString* error = nullptr);

    static bool decodePackage(const QByteArray& rawBytes, ObjectPackage* out, QString* error);
    static bool decodePackageWithSecret(const QByteArray& rawBytes, const QByteArray& secret,
                                        bool requireSiteKey, ObjectPackage* out, QString* error);

    static bool savePackageFile(const QString& path, const ObjectPackage& pkg, QString* error);
    static bool loadPackageFile(const QString& path, ObjectPackage* out, QString* error);

    static bool encodeRuntimeSnapshot(const RuntimeSnapshot& snap, QByteArray* outBytes,
                                      QString* error);
    static bool decodeRuntimeSnapshot(const QByteArray& rawBytes, RuntimeSnapshot* out,
                                      QString* error);
};

// 策略包发布前静态校验器（拦截非法限值、重复控制目标、禁区控制类型及 CALCID>0 虚点冲突）。
class PackageValidator {
public:
    static bool validate(const ObjectPackage& pkg, const ValidationCatalog& catalog,
                         QVector<ValidationIssue>* issues);
};

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_AGVC_PACKAGE_H
