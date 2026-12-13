#pragma once

#include <QByteArray>
#include <QString>
#include <QSet>
#include <QVector>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonParseError>
#include <QJsonValue>
#include <limits>

// Recovery and duplicate checks use start-time summaries. Edit sync requests
// full=1, sorted by updated_at, with no clock or chart data. Only the page
// envelope is common to both response shapes.
namespace VisualizerShotList {

// Summary rows omit coffee fields. Never interpret those omissions as edits.
struct Entry {
    QString visualizerId;
    qint64 clockEpoch = 0;
    qint64 updatedAtEpoch = 0;  // last change on visualizer.coffee, Unix seconds
};

// What the caller should do after this page.
enum class Verdict {
    NextPage,  // keep paging
    Done,      // all in-window shots collected
    Fail       // stop and surface `reason`
};

// Why a page failed (only meaningful when verdict == Fail). Callers map this to
// their own user-facing / internal message so each keeps its existing wording.
enum class FailReason {
    None,
    ParseError,    // body was not valid JSON / not an object
    MissingPaging, // 200 without a numeric paging.pages — likely an auth/error envelope
    PageCeiling    // hit the defensive page cap before the real end
};

struct PageResult {
    Verdict verdict = Verdict::Fail;
    FailReason reason = FailReason::None;
    QString parseError;         // JSON error text when reason == ParseError
    int totalPages = 0;         // paging.pages (for the caller's ceiling message)
    int count = -1;
    int pageNumber = -1;
    int rows = -1;
    QString account;
    bool completeFor(int page, int limit) const {
        const qint64 remaining = count - (page - 1LL) * limit;
        return reason == FailReason::None && !account.isEmpty() && pageNumber == page
            && count >= 0 && (page == 1 || remaining > 0)
            && totalPages == (qint64(count) + limit - 1) / limit
            && rows == qMin<qint64>(limit, remaining);
    }

    QVector<Entry> inWindow;    // this page's entries with clock ∈ [fromEpoch, toEpoch]
};

inline PageResult parseEnvelope(const QByteArray& body, QJsonArray& data)
{
    PageResult result;

    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        result.reason = FailReason::ParseError;
        result.parseError = perr.errorString();
        return result;
    }

    const QJsonObject root = doc.object();
    // A valid list response MUST carry a `paging` object with a numeric `pages`.
    // A 200 lacking it is almost certainly an auth/error envelope (e.g. an
    // expired session returning {}), NOT a legitimately empty library — treating
    // it as an empty success would silently report "nothing to import".
    const QJsonValue pagingVal = root.value("paging");
    if (!pagingVal.isObject() || !pagingVal.toObject().value("pages").isDouble()) {
        result.reason = FailReason::MissingPaging;
        return result;
    }
    result.totalPages = pagingVal.toObject().value("pages").toInt(-1);
    if (result.totalPages < 0) {
        result.reason = FailReason::MissingPaging;
        return result;
    }

    result.count = pagingVal.toObject().value("count").toInt(-1);
    result.pageNumber = pagingVal.toObject().value("page").toInt(-1);
    result.account = root.value("user_id").toString();
    data = root.value("data").toArray();
    if (root.value("data").isArray()) result.rows = int(data.size());
    result.verdict = Verdict::Done;
    return result;
}

// Process one page of GET /api/shots?page=N.
//   body               raw response bytes
//   page               1-based page number just fetched
//   maxPages           defensive page ceiling (hitting it before totalPages => PageCeiling)
//   fromEpoch/toEpoch  inclusive selection window in Unix seconds; pass
//                      toEpoch == std::numeric_limits<qint64>::max() for a
//                      lower-bound-only window (the uploader's back-sync case).
inline PageResult processPage(const QByteArray& body, int page, int maxPages,
                              qint64 fromEpoch, qint64 toEpoch)
{
    QJsonArray data;
    auto result = parseEnvelope(body, data);
    if (result.reason != FailReason::None) return result;
    result.verdict = Verdict::Fail;
    qint64 minClockThisPage = std::numeric_limits<qint64>::max();
    for (const QJsonValue& v : data) {
        const QJsonObject s = v.toObject();
        const QString id = s.value("id").toString();
        const qint64 clock = s.value("clock").toVariant().toLongLong();
        if (id.isEmpty() || clock <= 0) continue;
        minClockThisPage = qMin(minClockThisPage, clock);
        if (clock < fromEpoch || clock > toEpoch)
            continue;  // outside the requested window
        result.inWindow.append({id, clock, s.value("updated_at").toVariant().toLongLong()});
    }

    // Newest-first sort: once a whole page predates the window start, every later
    // page is older too, so all in-window shots have been collected.
    const bool wholePageOlder =
        !data.isEmpty() && minClockThisPage < fromEpoch;

    // Hitting the page ceiling BEFORE reaching the real end (and before we've
    // paged past the window) means older in-window shots may exist beyond the
    // cap. Reporting the partial result as "complete" would be silent data loss,
    // so fail loudly instead.
    if (page >= maxPages && page < result.totalPages && !wholePageOlder) {
        result.reason = FailReason::PageCeiling;
        return result;
    }

    const bool pagedOut = page >= result.totalPages;
    result.verdict = (pagedOut || wholePageOlder) ? Verdict::Done : Verdict::NextPage;
    return result;
}

// A partial list can prove presence, never absence. A bulk upload needs the
// latter, so reject hidden clocks, missing pages and moving pagination.
struct UploadHistory {
    QSet<QString> ids;
    QSet<qint64> clocks;
    QString account;
    int count = -1;
    bool fullHistory = false;
    static constexpr int pageSize = 100;

    Verdict add(const QByteArray& body, int page, int maxPages, qint64 now) {
        const auto list = processPage(body, page, maxPages, 0, std::numeric_limits<qint64>::max());
        if (list.verdict == Verdict::Fail || !list.completeFor(page, pageSize)
            || list.rows != list.inWindow.size() || ids.size() != (page - 1LL) * pageSize)
            return Verdict::Fail;
        if (page == 1) {
            count = list.count;
            account = list.account;
        }
        if (list.count != count || list.account != account) return Verdict::Fail;
        for (const Entry& entry : list.inWindow) {
            if (ids.contains(entry.visualizerId)) return Verdict::Fail;
            ids.insert(entry.visualizerId);
            clocks.insert(entry.clockEpoch);
            // Non-premium lists only include rows created in the last month.
            // A recent upload of an old shot has an old clock but a new updated_at.
            if (entry.updatedAtEpoch > 0 && entry.updatedAtEpoch < now - 32 * 86400)
                fullHistory = true;
        }
        if (list.verdict == Verdict::Done && ids.size() != count) return Verdict::Fail;
        return list.verdict;
    }

    bool safeToUpload(qint64 start, qint64 now) const {
        // Use less than the shortest calendar month when visibility is unknown.
        if (start <= 0 || start > now || (!fullHistory && start < now - 27 * 86400)) return false;
        // Same tolerance as shot import. A clock collision is a reason to skip,
        // never authority to link a row or overwrite a user's remote edits.
        for (int offset = -4; offset <= 4; ++offset)
            if (clocks.contains(start + offset)) return false;
        return true;
    }
};

}  // namespace VisualizerShotList
