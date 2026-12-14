.pragma library

// Dates are shown and typed in the host locale's order but stored as ISO yyyy-mm-dd.
// The helpers take the locale short-format string from the caller, so they are testable
// without a live locale and this .pragma library never touches the `Locale` enum.

function _pad2(n) { return String(n).padStart(2, '0') }

// "M/d/yy" -> ["M","d","y"]; ISO order when the pattern can't be parsed.
function dateOrderFromFormat(fmt) {
    if (!fmt) return ["y", "M", "d"]
    var order = []
    var seen = {}
    for (var i = 0; i < fmt.length; i++) {
        var c = fmt.charAt(i)
        var token = (c === 'y' || c === 'Y') ? "y"
                  : (c === 'M') ? "M"
                  : (c === 'd') ? "d" : ""
        if (token && !seen[token]) { seen[token] = true; order.push(token) }
    }
    return order.length === 3 ? order : ["y", "M", "d"]
}

// Locales that separate with words (CJK "yyyy年M月d日") get "-", not a stray ideograph.
function dateSeparatorFromFormat(fmt) {
    if (!fmt) return "-"
    var m = /[-\/.]/.exec(fmt)
    return m ? m[0] : "-"
}

// "month, then day, then year" for the accessible description. The caller supplies the
// localized `words` and `connector`, keeping translation lookups out of this library.
function orderWords(order, words, connector) {
    var w = words || { y: "year", M: "month", d: "day" }
    var c = (connector !== undefined && connector !== null) ? connector : ", then "
    var out = (order && order.length === 3) ? order : ["y", "M", "d"]
    return out.map(function (k) { return w[k] }).join(c)
}

// Caret index just after the Nth digit, so reformatting keeps the caret where the user was.
function caretForDigits(text, n) {
    if (n <= 0) return 0
    var count = 0
    for (var i = 0; i < text.length; i++) {
        var ch = text.charAt(i)
        if (ch >= '0' && ch <= '9') {
            count++
            if (count === n) return i + 1
        }
    }
    return text.length
}

// Format as you type: a separator is added only after a complete segment.
function formatAsTyped(text, order, separator) {
    var digits = (text || "").replace(/\D/g, "")
    var ord = (order && order.length === 3) ? order : ["y", "M", "d"]
    var out = ""
    var idx = 0
    for (var i = 0; i < ord.length && idx < digits.length; i++) {
        var len = ord[i] === "y" ? 4 : 2
        var seg = digits.substr(idx, len)
        if (i > 0 && out.length > 0) out += separator
        out += seg
        idx += len
        if (seg.length < len) break
    }
    return out
}

// "" for anything that isn't a complete valid date, so garbage never reaches storage.
function localizedToIso(text, order) {
    if (!text) return ""
    var nums = (text.split(/\D+/)).filter(function (s) { return s.length > 0 })
    if (nums.length !== 3) return ""
    var ord = (order && order.length === 3) ? order : ["y", "M", "d"]
    var seg = {}
    for (var i = 0; i < 3; i++) seg[ord[i]] = parseInt(nums[i], 10)
    var y = seg["y"], mo = seg["M"], d = seg["d"]
    if (isNaN(y) || isNaN(mo) || isNaN(d)) return ""
    if (y < 100) y += 2000           // 2-digit year → 20xx
    if (y < 1900 || y > 2100) return ""
    if (mo < 1 || mo > 12) return ""
    if (d < 1 || d > 31) return ""
    return y + "-" + _pad2(mo) + "-" + _pad2(d)
}

// Non-ISO input is returned unchanged.
function isoToLocalized(iso, order, separator) {
    if (!iso) return ""
    var m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(iso)
    if (!m) return iso
    var v = { y: m[1], M: m[2], d: m[3] }
    var ord = (order && order.length === 3) ? order : ["y", "M", "d"]
    return ord.map(function (k) { return v[k] }).join(separator || "-")
}

// m/d/yyyy, d/m/yyyy or yyyy/mm/dd -> yyyy-mm-dd; unchanged if the format is undeterminable.
function normalizeDateString(dateString) {
    if (!dateString || dateString.length === 0) return dateString

    if (/^\d{4}-\d{2}-\d{2}$/.test(dateString)) return dateString

    var sep = ""
    if (dateString.indexOf('/') >= 0) sep = '/'
    else if (dateString.indexOf('-') >= 0) sep = '-'
    else return dateString

    var parts = dateString.split(sep)
    if (parts.length !== 3) return dateString

    var p0 = parseInt(parts[0], 10)
    var p1 = parseInt(parts[1], 10)
    var p2 = parseInt(parts[2], 10)
    if (isNaN(p0) || isNaN(p1) || isNaN(p2)) return dateString

    var year, month, day

    if (parts[2].length === 4 || p2 > 31) {
        year = p2
        if (p0 > 12) {
            day = p0; month = p1
        } else if (p1 > 12) {
            month = p0; day = p1
        } else {
            // Ambiguous: assume US month/day.
            month = p0; day = p1
        }
    } else if (parts[0].length === 4 || p0 > 31) {
        year = p0; month = p1; day = p2
    } else {
        return dateString
    }

    if (year < 1900 || year > 2100) return dateString
    if (month < 1 || month > 12) return dateString
    if (day < 1 || day > 31) return dateString

    return year + "-"
        + String(month).padStart(2, '0') + "-"
        + String(day).padStart(2, '0')
}

// Local ISO yyyy-mm-dd for a Date (default now). Not toISOString(), which is UTC.
function toIso(d) {
    var date = d || new Date()
    return date.getFullYear() + "-" + _pad2(date.getMonth() + 1) + "-" + _pad2(date.getDate())
}

// True for a stored ISO yyyy-mm-dd date; legacy free text is not one.
function isIsoDate(s) {
    return /^\d{4}-\d{2}-\d{2}$/.test(s || "")
}

// The system locale, held by name: formatting with Qt.locale() itself asks the OS for
// every date (~0.1 ms on a Mac), while the same locale by name formats from Qt's own data.
// Use it with the system's own pattern. Not Qt.formatDate: QDate::toString formats in
// QLocale::c(), which gives English month names and Latin digits.
var _formattingLocale = null
function formattingLocale() {
    if (!_formattingLocale)
        _formattingLocale = Qt.locale(Qt.locale().name)
    return _formattingLocale
}

// "Nov 19, 4:08 AM" or "Nov 19, 04:08".
function shotTimeLabel(epochSeconds, locale, use12Hour) {
    if (!(epochSeconds > 0))
        return ""
    return new Date(epochSeconds * 1000).toLocaleString(locale, use12Hour ? "MMM d, h:mm AP" : "MMM d, HH:mm")
}
