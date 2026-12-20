#include "i18n.h"

#include <cctype>
#include <cstring>
#include <unordered_map>

namespace app {

namespace {

Language g_language = Language::English;

// Russian, in the wording the Russian client uses (ББ / БП / КС / ОФ shells, "приведённая броня").
const std::unordered_map<std::string, const char*>& russian() {
    static const std::unordered_map<std::string, const char*> t = {
        // tech tree
        {"TECH TREE", "ДЕРЕВО ИССЛЕДОВАНИЙ"},
        {"Settings", "Настройки"},
        {"Search vehicle", "Поиск техники"},
        {"No vehicles found", "Техника не найдена"},
        {"NEW TIER", "НОВЫЙ УРОВЕНЬ"},
        {"Tier %s  -  %s", "Уровень %s  -  %s"},
        {"Tier %s - %s", "Уровень %s - %s"},
        {"Click to view the armor", "Нажмите, чтобы посмотреть бронирование"},
        {"PREMIUM", "ПРЕМИУМ"},
        {"OTHER", "ДРУГИЕ"},
        {"OTHER VEHICLES", "ДРУГАЯ ТЕХНИКА"},
        {"premium vehicles", "премиум техника"},
        {"other vehicles", "другая техника"},
        {"+%d more", "ещё %d"},
        {"Light tank", "Лёгкий танк"},
        {"Medium tank", "Средний танк"},
        {"Heavy tank", "Тяжёлый танк"},
        {"Tank destroyer", "ПТ-САУ"},
        {"SPG", "САУ"},
        {"Vehicle", "Техника"},
        {"Cannot open vehicle", "Не удалось открыть технику"},

        // settings
        {"SETTINGS", "НАСТРОЙКИ"},
        {"Armor collision model viewer", "Просмотр моделей бронирования"},
        {"GAME FOLDER", "ПАПКА ИГРЫ"},
        {"BROWSE...", "ОБЗОР..."},
        {"Select your game folder", "Выберите папку игры"},
        {"No folder dialog is available on this system (install zenity or kdialog). Type the path instead.",
         "В системе нет окна выбора папки (установите zenity или kdialog). Введите путь вручную."},
        {"Found: %s", "Найдено: %s"},
        {"Mir Tankov", "Мир танков"},
        {"language %s", "язык %s"},
        {"Select the folder that contains res/packages.", "Выберите папку, в которой есть res/packages."},
        {"FOUND ON THIS COMPUTER", "НАЙДЕНО НА ЭТОМ КОМПЬЮТЕРЕ"},
        {"CANCEL", "ОТМЕНА"},
        {"CONTINUE", "ПРОДОЛЖИТЬ"},
        {"No vehicles found in this game folder.", "В этой папке игры нет техники."},

        // updates
        {"UPDATES", "ОБНОВЛЕНИЯ"},
        {"Version %s", "Версия %s"},
        {"CHECK FOR UPDATES", "ПРОВЕРИТЬ ОБНОВЛЕНИЯ"},
        {"Checking for updates...", "Проверка обновлений..."},
        {"You have the latest version.", "Установлена последняя версия."},
        {"Version %s is available.", "Доступна версия %s."},
        {"UPDATE", "ОБНОВИТЬ"},
        {"WHAT'S NEW", "ЧТО НОВОГО"},
        {"Downloading and checking the update...", "Загрузка и проверка обновления..."},
        {"The update is installed. Restart the program to use it.", "Обновление установлено. Перезапустите программу."},
        {"RESTART", "ПЕРЕЗАПУСТИТЬ"},
        {"OPEN RELEASES", "ОТКРЫТЬ РЕЛИЗЫ"},
        {"Check for updates at startup", "Проверять обновления при запуске"},
        {"Update %s", "Обновление %s"},
        {"A new version is available", "Доступна новая версия"},
        {"No releases are published yet.", "Релизов пока нет."},
        {"Cannot reach GitHub: ", "Нет связи с GitHub: "},
        {"GitHub sent an unexpected answer.", "GitHub прислал неожиданный ответ."},
        {"There is no release build for this platform.", "Для этой платформы нет сборки релиза."},
        {"The release has no signed build for this platform.", "В релизе нет подписанной сборки для этой платформы."},
        {"Download failed: ", "Ошибка загрузки: "},
        {"The release signature is not valid. Nothing was installed.", "Подпись релиза недействительна. Ничего не установлено."},
        {"The release does not list this platform's file.", "В релизе нет файла для этой платформы."},
        {"The release is not newer than this version. Nothing was installed.", "Релиз не новее этой версии. Ничего не установлено."},
        {"The downloaded file does not match the release. Nothing was installed.",
         "Загруженный файл не совпадает с релизом. Ничего не установлено."},
        {"Cannot write to the program's folder. Download the release by hand.",
         "Нет доступа к папке программы. Скачайте релиз вручную."},
        {"Cannot replace the program file. Download the release by hand.",
         "Не удалось заменить файл программы. Скачайте релиз вручную."},

        // viewer
        {"Back to the tech tree (Esc)", "Назад к дереву исследований (Esc)"},
        {"Configuration", "Конфигурация"},
        {"Armor", "Броня"},
        {"Penetration", "Пробитие"},
        {"Chassis", "Ходовая"},
        {"Hull", "Корпус"},
        {"Turret", "Башня"},
        {"Gun", "Орудие"},
        {"Display", "Отображение"},
        {"Triangle edges", "Рёбра треугольников"},
        {"Highlight primary armor", "Выделить основную броню"},
        {"The front, side and rear plates the game uses for the vehicle's nominal armor values.",
         "Лобовые, бортовые и кормовые листы, по которым игра указывает номинальную броню техники."},
        {"%g mm", "%g мм"},
        {"0 mm (no armor)", "0 мм (без брони)"},
        {"Module (not armor)", "Модуль (не броня)"},
        {"Drag: rotate | right-drag: pan | wheel: zoom", "ЛКМ: вращение | ПКМ: сдвиг | колесо: масштаб"},

        // penetration
        {"Attacker", "Атакующий"},
        {"Choose a vehicle", "Выберите технику"},
        {"Change", "Сменить"},
        {"Cannot load %s: %s", "Не удалось загрузить %s: %s"},
        {"This gun has no shells to compare.", "У этого орудия нет снарядов для сравнения."},
        {"Distance", "Дистанция"},
        {"%.0f m", "%.0f м"},
        {"%.0f mm", "%.0f мм"},
        {"%.0f HP", "%.0f ед."},
        {"AP", "ББ"},
        {"APCR", "БП"},
        {"HEAT", "КС"},
        {"HE", "ОФ"},
        {"%s, %.0f mm caliber", "%s, калибр %.0f мм"},
        {"Penetration %.0f mm at 100 m, %.0f mm at 500 m", "Пробитие %.0f мм на 100 м, %.0f мм на 500 м"},
        {"Ricochet from %.0f\xc2\xb0", "Рикошет от %.0f\xc2\xb0"},
        {"Normalization %.0f\xc2\xb0", "Нормализация %.0f\xc2\xb0"},
        {"Result from this view", "Результат с этого ракурса"},
        {"Penetrates", "Пробивает"},
        {"May penetrate (spread \xc2\xb1" "25%)", "Может пробить (разброс \xc2\xb1" "25%)"},
        {"Won't penetrate", "Не пробивает"},
        {"Ricochet", "Рикошет"},
        {"No damage (spaced armor, tracks, misses)", "Без урона (экраны, гусеницы, мимо)"},
        {"Shots come from the camera. Rotate the model to change the angle.",
         "Выстрел идёт из камеры. Поверните модель, чтобы изменить угол."},
        {"Search vehicles", "Поиск техники"},
        {"All tiers", "Все уровни"},
        {"All classes", "Все классы"},
        {"Light tanks", "Лёгкие танки"},
        {"Medium tanks", "Средние танки"},
        {"Heavy tanks", "Тяжёлые танки"},
        {"Tank destroyers", "ПТ-САУ"},
        {"SPGs", "САУ"},
        {"All nations", "Все нации"},
        {"Choose a shell", "Выберите снаряд"},
        {"No armor in the way", "На пути нет брони"},
        {"%g mm at %.0f\xc2\xb0, effective %.0f mm", "%g мм под %.0f\xc2\xb0, приведённая %.0f мм"},
        {"then ", "затем "},
        {"spaced ", "экран "},
        {"Effective in total: %.0f mm", "Всего приведённой: %.0f мм"},
        {"Penetration: %.0f mm (%.0f-%.0f)", "Пробитие: %.0f мм (%.0f-%.0f)"},
        {"Penetrates: %.0f%% chance", "Пробивает: шанс %.0f%%"},
        {"No damage: stopped by spaced armor or tracks", "Без урона: остановлен экраном или гусеницей"},
        {"No damage: misses the main armor", "Без урона: мимо основной брони"},
    };
    return t;
}

}  // namespace

void setLanguageFor(const std::string& clientLanguage) {
    std::string l;
    for (char c : clientLanguage) l += (char)tolower((unsigned char)c);
    g_language = l.rfind("ru", 0) == 0 ? Language::Russian : Language::English;
}

Language currentLanguage() { return g_language; }

const char* tr(const char* english) {
    if (g_language == Language::Russian) {
        auto it = russian().find(english);
        if (it != russian().end()) return it->second;
    }
    return english;
}

}  // namespace app
