#include "arp/front/byte_transport.h"

namespace arp {
namespace front {

ByteTransport::ByteTransport(QObject* parent)
    : QObject(parent)
    , m_errorText()
{
}

ByteTransport::~ByteTransport()
{
}

QString ByteTransport::errorText() const
{
    return m_errorText;
}

void ByteTransport::setErrorText(const QString& text)
{
    m_errorText = text;
    emit errorOccurred(text);
}

}  // namespace front
}  // namespace arp
