#pragma once

#include <QtTest>

#include "core/translationmanager.h"

// Stages a saved user edit of one key, marked as a user override. The app edits by
// fallback text (setGroupTranslation), which does not record an override.
struct TranslationTestAccess
{
    static void setTranslation(TranslationManager& tm, const QString& key, const QString& text)
    {
        tm.m_translations[key] = text;
        tm.m_aiGenerated.remove(key);
        tm.m_userOverrides.insert(key);
        QVERIFY(tm.saveTranslations());
        QVERIFY(tm.saveUserOverrides());
        tm.recalculateUntranslatedCount();
        tm.m_translationVersion++;
        emit tm.translationsChanged();
    }
};
