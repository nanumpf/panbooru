#include "motion.h"

#include "reducedmotion.h"

Motion::Motion(QObject *parent)
    : QObject(parent), m_systemReduced(panbooru::app::systemReducedMotion())
{
}

void Motion::setForceReduced(bool v)
{
    if (v == m_forceReduced)
        return;
    const bool was = reduced();
    m_forceReduced = v;
    emit forceReducedChanged();
    if (was != reduced())
        emit reducedChanged();
}
