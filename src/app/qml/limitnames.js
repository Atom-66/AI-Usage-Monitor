.pragma library

// Generated from i18n/{en,pl}.json by scripts/gen_applet_limitnames.py.
// Do not edit by hand; run the generator after changing limit translations.
var KEYS = {
    "5-hour limit": "limit5HourLimit",
    "Weekly limit": "limitWeeklyLimit",
    "Monthly allowance": "limitMonthlyAllowance",
    "Daily limit": "limitDailyLimit",
    "Monthly limit": "limitMonthlyLimit",
    "Hourly limit": "limitHourlyLimit",
    "Session limit": "limitSessionLimit",
    "Additional limit": "limitAdditionalLimit",
    "API key spending limit": "limitApiKeySpendingLimit",
    "Monthly budget": "limitMonthlyBudget",
    "AI credits this month": "limitAiCreditsThisMonth",
    "Premium requests this month": "limitPremiumRequestsThisMonth",
    "Opus weekly limit": "limitOpusWeeklyLimit",
    "Sonnet weekly limit": "limitSonnetWeeklyLimit",
    "Extra usage this month": "limitExtraUsageThisMonth",
    "Gemini Models": "limitGroupGeminiModels",
    "Claude and GPT models": "limitGroupClaudeGpt",
    "Gemini Models — Weekly limit": "limitGeminiModelsWeekly",
    "Gemini Models — 5-hour limit": "limitGeminiModels5Hour",
    "Claude and GPT models — Weekly limit": "limitClaudeGptWeekly",
    "Claude and GPT models — 5-hour limit": "limitClaudeGpt5Hour"
};

function translate(name, strings) {
    if (!strings)
        return name;
    var text = String(name || "");
    if (Object.prototype.hasOwnProperty.call(KEYS, text)) {
        var value = strings[KEYS[text]];
        if (typeof value === "string" && value.length > 0)
            return value;
        return text;
    }
    var sep = " — ";
    var idx = text.indexOf(sep);
    if (idx > 0) {
        var left = text.substring(0, idx);
        var right = text.substring(idx + sep.length);
        var translatedLeft = translate(left, strings);
        var translatedRight = translate(right, strings);
        if (translatedRight !== right && translatedRight.length > 0)
            translatedRight = translatedRight.charAt(0).toLowerCase() + translatedRight.slice(1);
        if (translatedLeft !== left || translatedRight !== right)
            return translatedLeft + sep + translatedRight;
    }
    return text;
}
