#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [BeanBase], the coffee-bag detail pipeline: the product
// URL's state, archive recovery, the AI product-page search and page extraction.
// Tiers are in core/logtags.h.
//
//     [BeanBase][Link] Stored URL is gone (404): https://roaster.example/p
//     [BeanBase][Image] Refusing unsafe cache key ../x
//
// One marker for every stage: "no picture on this bag" and "Get info did nothing"
// are usually the same dead URL seen from two screens. INFO records which stage
// ran or declined, because the recurring report is that nothing visibly happened.

#define BEANBASE_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_BEANBASE, tag, msg, qInfo)
#define BEANBASE_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_BEANBASE, tag, msg, qWarning)
