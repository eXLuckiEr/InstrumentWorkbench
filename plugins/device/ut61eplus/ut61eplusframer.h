#pragma once
#include "iwp/iframer.h"
#include "ut61core.h"

// Cuts the byte stream of the UT61E+ into whole messages (AB CD len ... checksum). Every message is an answer.
class Ut61Framer : public iwp::IFramer
{
public:
    QList<QByteArray> feed(const QByteArray &incoming) override
    {
        QList<QByteArray> out;
        const auto *p = reinterpret_cast<const uint8_t *>(incoming.constData());
        for (const auto &m : m_scanner.feed(p, static_cast<size_t>(incoming.size())))
            out.append(QByteArray(reinterpret_cast<const char *>(m.data()), static_cast<qsizetype>(m.size())));
        return out;
    }
    void reset() override { m_scanner.reset(); }
    QVariantMap stats() const override
    {
        QVariantMap st;
        st.insert(QStringLiteral("crcErrors"), quint64(m_scanner.badChecksum()));
        st.insert(QStringLiteral("droppedBytes"), quint64(m_scanner.droppedBytes()));
        return st;
    }

private:
    ut61::Scanner m_scanner;
};
