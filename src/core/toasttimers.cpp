#include "core/toasttimers.h"

#include <algorithm>

namespace panbooru::core
{

int ToastTimers::arm(const QString &id, int durationMs, qint64 nowMs)
{
    m_states.insert(id, {durationMs, nowMs, true});
    return durationMs;
}

void ToastTimers::pause(const QString &id, qint64 nowMs)
{
    auto found = m_states.find(id);
    if (found == m_states.end() || !found->running)
        return;
    found->left = found->left - (nowMs - found->since);
    found->since = nowMs;
    found->running = false;
}

std::optional<int> ToastTimers::resume(const QString &id, qint64 nowMs)
{
    auto found = m_states.find(id);
    if (found == m_states.end() || found->running)
        return std::nullopt;
    const int delay = int(std::max<qint64>(found->left, kToastResumeMin));
    found->left = delay;
    found->since = nowMs;
    found->running = true;
    return delay;
}

void ToastTimers::dismiss(const QString &id)
{
    m_states.remove(id);
}

bool ToastTimers::running(const QString &id) const
{
    const auto found = m_states.constFind(id);
    return found != m_states.constEnd() && found->running;
}

std::optional<qint64> ToastTimers::remaining(const QString &id) const
{
    const auto found = m_states.constFind(id);
    if (found == m_states.constEnd())
        return std::nullopt;
    return found->left;
}

} // namespace panbooru::core
