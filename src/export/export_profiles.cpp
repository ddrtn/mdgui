#include "export_profiles.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <algorithm>

namespace {
constexpr auto key = "export/namedProfiles";
constexpr int maximumProfiles = 64;
constexpr int maximumBytes = 256 * 1024;

bool fail(QString* error, const QString& message)
{
    if (error) { *error = message; }
    return false;
}

QString normalizedName(const QString& name)
{
    return name.trimmed().normalized(QString::NormalizationForm_C);
}

QString identity(const QString& name)
{
    return normalizedName(name).toCaseFolded();
}

bool validName(const QString& name)
{
    if (name.isEmpty() || name.size() > 80 || name != normalizedName(name)) { return false; }
    for (const auto character : name) {
        if (character.category() == QChar::Other_Control || character.category() == QChar::Separator_Line
            || character == QChar::ParagraphSeparator) { return false; }
    }
    return true;
}

template <typename Text> QJsonObject textJson(const Text& text)
{
    return {{"enabled", text.enabled}, {"family", text.family}, {"size", text.sizePt}};
}

QJsonObject encode(const ExportProfile& profile)
{
    const auto& o = profile.options;
    const auto& p = o.page;
    const auto& a = o.paragraph;
    return {{"name", profile.name}, {"format", static_cast<int>(profile.format)},
        {"pdfFont", o.pdfFont}, {"pdfMonoFont", o.pdfMonoFont},
        {"pdfSize", static_cast<int>(o.pdfText.size)},
        {"pdfVectorMath", o.pdfVectorMath},
        {"odtEditableMath", o.odtEditableMath},
        {"htmlEpubMathml", o.htmlEpubMathml},
        {"page", QJsonObject{{"paper", static_cast<int>(p.paper)}, {"landscape", p.landscape},
            {"width", p.widthMm}, {"height", p.heightMm}, {"left", p.leftMm},
            {"right", p.rightMm}, {"top", p.topMm}, {"bottom", p.bottomMm}}},
        {"paragraph", QJsonObject{{"enabled", a.enabled}, {"alignment", static_cast<int>(a.alignment)},
            {"firstLine", a.firstLineMm}, {"before", a.beforePt}, {"after", a.afterPt},
            {"spacing", a.lineSpacing}}},
        {"diagrams", QJsonObject{{"dpi", o.diagrams.dpi}, {"dark", o.diagrams.dark},
            {"keepSource", o.diagrams.keepSourceOnError},
            {"overflow", static_cast<int>(o.diagrams.overflow)}}},
        {"odt", textJson(o.odtText)}, {"html", textJson(o.htmlText)}, {"epub", textJson(o.epubText)}};
}

// A versioned, closed schema rejects wrong types/missing fields instead of
// silently turning damaged settings into a different, apparently valid profile.
bool sameSchema(const QJsonObject& value, const QJsonObject& schema)
{
    if (value.keys() != schema.keys()) { return false; }
    for (auto it = schema.begin(); it != schema.end(); ++it) {
        const auto field = value.value(it.key());
        if (field.type() != it.value().type()) { return false; }
        if (field.isObject() && !sameSchema(field.toObject(), it.value().toObject())) { return false; }
    }
    return true;
}

template <typename Text> void readText(const QJsonObject& object, Text& text)
{
    text.enabled = object["enabled"].toBool();
    text.family = object["family"].toString();
    text.sizePt = object["size"].toDouble();
}

ExportProfile decode(const QJsonObject& object)
{
    ExportProfile result;
    result.name = object["name"].toString();
    result.format = static_cast<ExportService::Format>(object["format"].toInt(-1));
    auto& o = result.options;
    o.pdfFont = object["pdfFont"].toString();
    o.pdfMonoFont = object["pdfMonoFont"].toString();
    o.pdfText.size = static_cast<PdfTextOptions::Size>(object["pdfSize"].toInt(-1));
    o.pdfVectorMath = object["pdfVectorMath"].toBool();
    o.odtEditableMath = object["odtEditableMath"].toBool();
    o.htmlEpubMathml = object["htmlEpubMathml"].toBool();
    const auto p = object["page"].toObject();
    o.page = {static_cast<PageOptions::Paper>(p["paper"].toInt(-1)), p["landscape"].toBool(),
        p["width"].toDouble(), p["height"].toDouble(), p["left"].toDouble(),
        p["right"].toDouble(), p["top"].toDouble(), p["bottom"].toDouble()};
    const auto a = object["paragraph"].toObject();
    o.paragraph = {a["enabled"].toBool(), static_cast<ParagraphOptions::Alignment>(a["alignment"].toInt(-1)),
        a["firstLine"].toDouble(), a["before"].toDouble(), a["after"].toDouble(), a["spacing"].toDouble()};
    const auto d = object["diagrams"].toObject();
    o.diagrams.dpi = d["dpi"].toInt(-1);
    o.diagrams.dark = d["dark"].toBool();
    o.diagrams.keepSourceOnError = d["keepSource"].toBool();
    o.diagrams.overflow = static_cast<DiagramOptions::OverflowPolicy>(d["overflow"].toInt(-1));
    readText(object["odt"].toObject(), o.odtText);
    readText(object["html"].toObject(), o.htmlText);
    readText(object["epub"].toObject(), o.epubText);
    return result;
}

bool valid(const ExportProfile& profile)
{
    const auto& o = profile.options;
    const int format = static_cast<int>(profile.format);
    const int overflow = static_cast<int>(o.diagrams.overflow);
    return validName(profile.name) && format >= 0 && format <= 4
        && o.page.isValid() && o.paragraph.isValid() && o.pdfText.isValid()
        && o.odtText.isValid() && o.htmlText.isValid() && o.epubText.isValid()
        && OdtTextOptions{true, o.pdfFont, 12}.isValid()
        && OdtTextOptions{true, o.pdfMonoFont, 12}.isValid()
        && (o.diagrams.dpi == 150 || o.diagrams.dpi == 300) && overflow >= 0 && overflow <= 2
        && o.diagrams.maximumWidthMm == 0 && o.diagrams.maximumHeightMm == 0;
}

bool write(QSettings& settings, const QList<ExportProfile>& profiles, QString* error)
{
    QJsonArray list;
    for (const auto& profile : profiles) { list.append(encode(profile)); }
    const auto data = QJsonDocument(QJsonObject{{"version", 4}, {"profiles", list}}).toJson(QJsonDocument::Compact);
    if (data.size() > maximumBytes) { return fail(error, QStringLiteral("Превышен размер хранилища профилей.")); }
    const auto previous = settings.value(key);
    const bool existed = settings.contains(key);
    settings.setValue(key, data);
    settings.sync(); // QSettings uses atomic synchronization for INI files by default.
    if (settings.status() == QSettings::NoError) { return true; }
    if (existed) { settings.setValue(key, previous); }
    else { settings.remove(key); }
    return fail(error, QStringLiteral("Не удалось сохранить профили. Проверьте доступ к настройкам."));
}

auto find(QList<ExportProfile>& profiles, const QString& name)
{
    return std::find_if(profiles.begin(), profiles.end(), [&](const auto& p) { return identity(p.name) == identity(name); });
}
} // namespace

QList<ExportProfile> ExportProfiles::load(QSettings& settings, QString* error)
{
    if (error) { error->clear(); }
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        fail(error, QStringLiteral("Не удалось прочитать настройки профилей.")); return {};
    }
    if (!settings.contains(key)) { return {}; }
    const auto data = settings.value(key).toByteArray();
    const auto document = data.size() <= maximumBytes ? QJsonDocument::fromJson(data) : QJsonDocument();
    const auto object = document.object();
    const auto array = object["profiles"].toArray();
    QList<ExportProfile> result;
    const bool legacy = object["version"].toDouble(-1) == 1;
    const bool previous = object["version"].toDouble(-1) == 2;
    const bool version3 = object["version"].toDouble(-1) == 3;
    bool good = document.isObject() && object.keys() == QStringList({"profiles", "version"})
        && (legacy || previous || version3 || object["version"].toDouble(-1) == 4)
        && object["profiles"].isArray() && array.size() <= maximumProfiles;
    for (const auto& item : array) {
        const auto profile = decode(item.toObject());
        auto schema = encode(ExportProfile{});
        auto canonical = encode(profile);
        if (legacy || previous || version3) { schema.remove("htmlEpubMathml"); canonical.remove("htmlEpubMathml"); }
        if (legacy) { schema.remove("pdfVectorMath"); canonical.remove("pdfVectorMath"); }
        if (legacy || previous) { schema.remove("odtEditableMath"); canonical.remove("odtEditableMath"); }
        good &= item.isObject() && sameSchema(item.toObject(), schema)
            && valid(profile) && find(result, profile.name) == result.end()
            && canonical == item.toObject(); // Also rejects fractional enum values.
        result.append(profile);
    }
    if (!good) {
        fail(error, QStringLiteral("Хранилище профилей повреждено или имеет неподдерживаемую версию. "
                                   "Сохранённые данные не изменены.")); return {};
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return identity(a.name) < identity(b.name); });
    return result;
}

bool ExportProfiles::save(QSettings& settings, const ExportProfile& profile, bool replace, QString* error)
{
    if (error) { error->clear(); }
    QString problem;
    auto profiles = load(settings, &problem);
    if (!problem.isEmpty()) { return fail(error, problem); }
    auto value = profile;
    value.name = normalizedName(value.name);
    if (!valid(value)) { return fail(error, QStringLiteral("Недопустимое имя или параметры профиля. Имя: 1–80 символов.")); }
    auto existing = find(profiles, value.name);
    if (replace) {
        if (existing == profiles.end()) { return fail(error, QStringLiteral("Профиль больше не существует.")); }
        *existing = value;
    } else {
        if (existing != profiles.end()) { return fail(error, QStringLiteral("Профиль с таким именем уже существует.")); }
        if (profiles.size() >= maximumProfiles) { return fail(error, QStringLiteral("Можно сохранить не более 64 профилей.")); }
        profiles.append(value);
    }
    return write(settings, profiles, error);
}

bool ExportProfiles::rename(QSettings& settings, const QString& name, const QString& newName, QString* error)
{
    if (error) { error->clear(); }
    QString problem;
    auto profiles = load(settings, &problem);
    if (!problem.isEmpty()) { return fail(error, problem); }
    const auto normalized = normalizedName(newName);
    if (!validName(normalized)) { return fail(error, QStringLiteral("Имя профиля должно содержать 1–80 символов без переводов строк.")); }
    auto existing = find(profiles, name);
    if (existing == profiles.end()) { return fail(error, QStringLiteral("Профиль больше не существует.")); }
    const auto collision = find(profiles, normalized);
    if (collision != profiles.end() && collision != existing) { return fail(error, QStringLiteral("Профиль с таким именем уже существует.")); }
    existing->name = normalized;
    return write(settings, profiles, error);
}

bool ExportProfiles::remove(QSettings& settings, const QString& name, QString* error)
{
    if (error) { error->clear(); }
    QString problem;
    auto profiles = load(settings, &problem);
    if (!problem.isEmpty()) { return fail(error, problem); }
    const auto existing = find(profiles, name);
    if (existing == profiles.end()) { return fail(error, QStringLiteral("Профиль больше не существует.")); }
    profiles.erase(existing);
    return write(settings, profiles, error);
}
