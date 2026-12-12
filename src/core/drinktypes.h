#pragma once

#include <QString>
#include <QStringList>

// Drink-type helpers for the recipe wizard (add-recipe-wizard-tea).
//
// Tea profile matching: the stock Decent tea profiles encode the tea type in
// their TITLE ("Tea portafilter/black tea", ".../Sencha", ".../Oolong 1st
// extraction", ".../tisane"). ProfilePicker lifts a profile whose title matches
// the bag's teaType to the top with a reason chip, and the recipe wizard uses a
// match to decide whether the bag's stated temperature applies. It is a ranking
// signal, not a gate: profile search is always available.
//
// Tea default temperatures (design D8): used by the wizard when the vendor
// stated nothing — sensible per-type steeping classes, never guessed per-bag.

namespace DrinkTypes {

// Does this profile title name the given tea type? Keyword table over the 15
// stock tea_portafilter titles; matching is case-insensitive substring on the
// title. "sensha" covers the stock Blue Willow Tsuyuhikari Sensha spelling.
inline bool teaProfileMatchesType(const QString& profileTitle, const QString& teaType)
{
    const QString title = profileTitle.toLower();
    const QString type = teaType.trimmed().toLower();
    if (title.isEmpty() || type.isEmpty())
        return false;

    struct Keyword { const char* type; const char* titleWord; };
    static const Keyword kKeywords[] = {
        { "black",  "black tea" },
        { "green",  "green" },      // Japanese/Chinese/Yunnan green
        { "green",  "sencha" },
        { "green",  "sensha" },
        { "oolong", "oolong" },
        { "white",  "white tea" },
        { "herbal", "tisane" },
        { "pu-erh", "pu-erh" },
        { "pu-erh", "puerh" },
        { "pu-erh", "pu erh" },
    };
    for (const Keyword& k : kKeywords) {
        if (type == QLatin1String(k.type) && title.contains(QLatin1String(k.titleWord)))
            return true;
    }
    return false;
}

// Does this recipe drink type carry a grind? Tea family ("tea",
// "tea_hotwater") stores no grind — a dial edit while a tea recipe is active
// must not turn it into a recipe that grinds (fix-recipe-grind-integrity).
// An empty type reads as coffee: recipes without a stored drink_type predate
// migration 28, which shipped together with tea recipes, so a stored-empty
// tea recipe does not occur in practice.
inline bool hasGrind(const QString& drinkType)
{
    return !drinkType.startsWith(QLatin1String("tea"));
}

// Per-type default brew temperature (Celsius) for tea bags whose vendor
// stated nothing. Steeping classes, not per-bag guesses.
inline double defaultTeaTempC(const QString& teaType)
{
    const QString type = teaType.trimmed().toLower();
    if (type == QLatin1String("green") || type == QLatin1String("white"))
        return 80;
    if (type == QLatin1String("oolong"))
        return 90;
    if (type == QLatin1String("pu-erh"))
        return 95;
    if (type == QLatin1String("herbal"))
        return 100;
    if (type == QLatin1String("black"))
        return 98;
    return 90;  // unknown type: middle of the road
}

} // namespace DrinkTypes
