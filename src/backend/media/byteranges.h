#pragma once

#include <QMap>
#include <QtGlobal>

namespace panbooru::backend
{

/// Which bytes of a file are there: disjoint ranges, merged where they touch.
class ByteRanges
{
public:
    void add(qint64 first, qint64 length)
    {
        if (length <= 0)
            return;
        qint64 end = first + length;
        auto it = m_ranges.upperBound(first); // the first range starting after `first`
        if (it != m_ranges.begin()) {
            const auto before = std::prev(it);
            if (before.value() >= first) {
                first = before.key();
                end = qMax(end, before.value());
                it = m_ranges.erase(before);
            }
        }
        while (it != m_ranges.end() && it.key() <= end) {
            end = qMax(end, it.value());
            it = m_ranges.erase(it);
        }
        m_ranges.insert(first, end);
    }

    /// Bytes there without a gap from `pos` on.
    qint64 available(qint64 pos) const
    {
        auto it = m_ranges.upperBound(pos);
        if (it == m_ranges.begin())
            return 0;
        --it;
        return qMax<qint64>(0, it.value() - pos);
    }

    /// Start of the first range after `pos`, or `total` when nothing follows.
    qint64 nextStart(qint64 pos, qint64 total) const
    {
        const auto it = m_ranges.upperBound(pos);
        return it == m_ranges.end() ? total : qMin(it.key(), total);
    }

    /// First missing byte at or after `pos`, going round to the start; -1 when nothing is missing.
    qint64 firstGap(qint64 pos, qint64 total) const
    {
        const qint64 after = pos + available(pos);
        if (after < total)
            return after;
        const qint64 fromStart = available(0);
        return fromStart < total ? fromStart : -1;
    }

    qint64 size() const
    {
        qint64 sum = 0;
        for (auto it = m_ranges.begin(); it != m_ranges.end(); ++it)
            sum += it.value() - it.key();
        return sum;
    }

    void clear() { m_ranges.clear(); }

private:
    QMap<qint64, qint64> m_ranges; ///< first byte -> one past the last
};

} // namespace panbooru::backend
