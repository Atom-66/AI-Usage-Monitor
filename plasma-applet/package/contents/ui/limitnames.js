.pragma library

// Generated from i18n/{en,pl}.json by scripts/gen_applet_limitnames.py.
// Do not edit by hand; run the generator after changing limit translations.
var POLISH = {
    "5-hour limit": "Limit 5-godzinny",
    "Weekly limit": "Limit tygodniowy",
    "Monthly allowance": "Miesięczny limit",
    "Daily limit": "Limit dzienny",
    "Monthly limit": "Limit miesięczny",
    "API key spending limit": "Limit wydatków klucza API",
    "Monthly budget": "Miesięczny budżet",
    "AI credits this month": "Kredyty AI w tym miesiącu",
    "Premium requests this month": "Żądania premium w tym miesiącu",
    "Opus weekly limit": "Limit tygodniowy Opus",
    "Sonnet weekly limit": "Limit tygodniowy Sonnet",
    "Extra usage this month": "Dodatkowe użycie w tym miesiącu",
    "Gemini Models — Weekly limit": "Modele Gemini — limit tygodniowy",
    "Gemini Models — 5-hour limit": "Modele Gemini — limit 5-godzinny",
    "Claude and GPT models — Weekly limit": "Modele Claude i GPT — limit tygodniowy",
    "Claude and GPT models — 5-hour limit": "Modele Claude i GPT — limit 5-godzinny"
};

function translate(name, lang) {
    if (String(lang || "").toLowerCase() === "pl" && Object.prototype.hasOwnProperty.call(POLISH, name))
        return POLISH[name];
    return name;
}
