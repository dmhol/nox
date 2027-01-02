#include "core/i18n.hpp"
#include <unordered_map>

namespace nox::i18n {
namespace {

Language g_lang{Language::English};

const std::unordered_map<std::string_view, const char*> UK_MAP = {
    // Tabs
    {"Apps", "Апки"},
    {"Files", "Файли"},
    {"Transfers", "Передача"},
    {"Atmosphère", "Atmosphère"},
    {"Updates", "Оновлення"},
    {"Options", "Опції"},

    // Common buttons / hints
    {"Tabs", "Вкладки"},
    {"Select", "Обрати"},
    {"Open", "Відкрити"},
    {"Launch", "Запустити"},
    {"Back", "Назад"},
    {"Actions", "Дії"},
    {"Cancel", "Скасувати"},
    {"Confirm", "Підтвердити"},
    {"Yes", "Так"},
    {"No", "Ні"},
    {"OK", "OK"},
    {"Close", "Закрити"},
    {"Exit", "Вихід"},
    {"ON", "УВІМК"},
    {"OFF", "ВИМК"},
    {"Refresh", "Оновити"},
    {"Delete", "Видалити"},
    {"Install", "Встановити"},
    {"Update", "Оновити"},
    {"Scroll", "Гортати"},
    {"Working...", "Виконується..."},

    // Top / Bottom status
    {"Full RAM", "Full RAM"},
    {"Applet", "Аплет"},
    {"SD", "SD"},
    {"NAND", "NAND"},
    {"microSD", "microSD"},
    {"Switch NAND", "Пам'ять Switch"},

    // Apps tab
    {"Grid", "Сітка"},
    {"List", "Список"},
    {"Pin", "Закріпити"},
    {"Unpin", "Відкріпити"},
    {"3 Cores", "3 ядра"},
    {"4 Cores", "4 ядра"},
    {"No homebrew apps found in /switch", "Програми .nro у /switch не знайдені"},
    {"Delete Homebrew", "Видалити програму"},
    {"Delete this .nro file from microSD?", "Видалити цей .nro файл із microSD?"},
    {"4-core launch requires Nox Forwarder", "Для запуску на 4 ядрах потрібен форвардер Nox"},
    {"Create Forwarder", "Створити форвардер"},
    {"Installing Forwarder", "Встановлення форвардера"},
    {"Forwarder installed!", "Форвардер встановлено!"},
    {"Failed to install forwarder", "Помилка встановлення форвардера"},
    {"Open Folder", "Відкрити папку"},
    {"Rename Folder", "Перейменувати папку"},
    {"Delete Folder", "Видалити папку"},
    {"Move to Folder", "Перемістити в папку"},
    {"Remove from Folder", "Прибрати з папки"},
    {"+ New Folder", "+ Нова папка"},
    {"Folder name", "Назва папки"},
    {"Folder created", "Папку створено"},
    {"Folder already exists", "Така папка вже існує"},
    {"Folder deleted", "Папку видалено"},
    {"Folder renamed", "Папку перейменовано"},
    {"Moved to folder", "Переміщено в папку"},
    {"Removed from folder", "Прибрано з папки"},
    {"Delete this folder? Apps inside will stay in Apps.", "Видалити папку? Апки повернуться в загальний список."},

    // Files tab
    {"Copy", "Копіювати"},
    {"Move", "Перенести"},
    {"Paste", "Вставити"},
    {"Rename", "Перейменувати"},
    {"New Folder", "Нова папка"},
    {"Extract ZIP", "Розпакувати ZIP"},
    {"Empty folder", "Порожня папка"},
    {"File Actions", "Дії з файлом"},
    {"Install Game", "Встановлення гри"},
    {"Choose destination storage:", "Оберіть пам'ять для встановлення:"},
    {"Install to microSD", "На microSD"},
    {"Install to Switch NAND", "У пам'ять Switch (NAND)"},
    {"Delete item?", "Видалити елемент?"},
    {"Delete selected items?", "Видалити обрані елементи?"},
    {"Pasting...", "Копіювання..."},
    {"Moving...", "Перенесення..."},
    {"Extracting ZIP...", "Розпакування ZIP..."},
    {"Installing...", "Встановлення..."},
    {"Installed successfully!", "Успішно встановлено!"},
    {"Installation failed", "Помилка встановлення"},
    {"No USB drive connected", "USB-диск не підключено"},
    {"Read-only USB drive", "USB-диск лише для читання"},
    {"Launch .nro", "Запустити .nro"},
    {"Enter name", "Введіть назву"},

    // MTP tab
    {"Enable MTP", "Увімкнути MTP"},
    {"Disable MTP", "Вимкнути MTP"},
    {"MTP Active — connect USB cable to PC", "MTP активний — підключіть USB до ПК"},
    {"MTP Disabled", "MTP вимкнений"},
    {"USB Connected", "USB підключено"},
    {"Waiting for USB cable", "Очікування USB-кабелю"},
    {"Full read/write access to microSD", "Повний доступ до microSD з ПК"},
    {"Drop NSP / NSZ / XCI / XCZ → microSD", "Кидайте NSP / NSZ / XCI / XCZ → microSD"},
    {"Drop NSP / NSZ / XCI / XCZ → Switch NAND", "Кидайте NSP / NSZ / XCI / XCZ → NAND Switch"},
    {"Installing via MTP...", "Встановлення через MTP..."},
    {"Copying to microSD...", "Копіювання на microSD..."},
    {"Copying to PC...", "Копіювання на ПК..."},
    {"Files", "Файлів"},
    {"Copied", "Скопійовано"},
    {"Deleting...", "Видалення..."},
    {"Deleted", "Видалено"},
    {"Free space grows as files are deleted", "Вільне місце додається поступово"},
    {"Failed to start MTP server", "Не вдалося запустити MTP-сервер"},

    // FTP tab
    {"Enable FTP", "Увімкнути FTP"},
    {"Disable FTP", "Вимкнути FTP"},
    {"FTP Server Running", "FTP-сервер працює"},
    {"FTP Server Stopped", "FTP-сервер зупинено"},
    {"No Wi-Fi / Network", "Немає мережі / Wi-Fi"},
    {"/install target storage", "Пам'ять для папки /install"},
    {"Upload NSP / NSZ / XCI / XCZ to /install to install over network", "Закиньте NSP / NSZ / XCI / XCZ у /install для інсталяції по мережі"},
    {"Installing via FTP...", "Встановлення через FTP..."},
    {"Config: /config/ftpsrv/config.ini (Anonymous by default)", "Конфіг: /config/ftpsrv/config.ini (анонімно за замовчуванням)"},

    // Updates tab (Atmosphere + Nox)
    {"Check Updates", "Перевірити"},
    {"Installed (exosphere)", "Встановлено (exosphere)"},
    {"Installed", "Встановлено"},
    {"Latest on GitHub", "Останній на GitHub"},
    {"Checking GitHub...", "Перевірка GitHub..."},
    {"Up to date", "Актуальна версія"},
    {"Update available", "Доступне оновлення"},
    {"Update Atmosphère", "Оновити Atmosphère"},
    {"Update Nox", "Оновити Nox"},
    {"User configs (override_config.ini, hosts) are preserved.", "Ваші конфіги (override_config.ini, hosts) зберігаються."},
    {"Updates in place and restarts automatically.", "Оновлюється автоматично з перезапуском."},
    {"Reinstall Nox?", "Перевстановити Nox?"},
    {"Not enough free space on microSD (need 150 MB)", "Недостатньо місця на microSD (потрібно 150 МБ)"},
    {"Downloading Atmosphère...", "Завантаження Atmosphère..."},
    {"Downloading fusee.bin...", "Завантаження fusee.bin..."},
    {"Extracting Atmosphère...", "Розпакування Atmosphère..."},
    {"Preparing Nox Updater payload...", "Підготовка Nox Updater..."},
    {"Applying Atmosphère...", "Встановлення Atmosphère..."},
    {"Atmosphère staged! Reboot now to install via Nox Updater?", "Atmosphère підготовлено! Перезавантажити в Nox Updater для встановлення?"},
    {"Atmosphère updated! Reboot now?", "Atmosphère оновлено! Перезавантажити зараз?"},
    {"Failed to arm Hekate reboot config", "Не вдалося підготувати конфіг перезавантаження Hekate"},
    {"Reboot Now", "Перезавантажити"},
    {"Later", "Пізніше"},
    {"Failed to check GitHub", "Помилка перевірки GitHub"},
    {"Atmosphère update failed", "Помилка оновлення Atmosphère"},
    {"Reinstall Atmosphère?", "Перевстановити Atmosphère?"},
    {"Installed version is already up to date:", "Встановлена версія вже актуальна:"},
    {"Are you sure you want to reinstall?", "Справді хочеш перевстановити?"},
    {"Reinstall", "Перевстановити"},

    // Options tab
    {"Nox Self-Updater", "Самооновлення Nox"},
    {"Check & Update", "Перевірити й оновити"},
    {"Install Nox Forwarder (3 Cores)", "Форвардер Nox (3 ядра)"},
    {"Install Nox Forwarder (4 Cores)", "Форвардер Nox (4 ядра)"},
    {"Launches Nox from HOME Menu in Full RAM", "Запускає Nox із HOME-меню у Full RAM"},
    {"Default install target", "Пам'ять інсталяції за замовчуванням"},
    {"Auto-start FTP on launch", "Автозапуск FTP при старті"},
    {"Auto-start USB MTP", "Автозапуск USB MTP"},
    {"Language", "Мова"},
    {"USB HDD read-only", "USB-диски лише для читання"},
    {"Reboot Console", "Перезавантажити консоль"},
    {"Nox is up to date", "У вас остання версія Nox"},
    {"Downloading Nox update...", "Завантаження оновлення Nox..."},
    {"Nox updated! Restarting...", "Nox оновлено! Перезапуск..."},
    {"Self-update failed", "Помилка самооновлення"},
    {"Configure GitHub repo in app_config.hpp", "Вкажіть GitHub-репо в app_config.hpp"},

    // YATI engine strings
    {"Updating ncm database", "Оновлення бази NCM"},
    {"Pushing application record", "Реєстрація застосунку"},
};

} // namespace

void SetLanguage(Language lang) {
    g_lang = lang;
}

Language GetLanguage() {
    return g_lang;
}

const char* Tr(const char* key) {
    if (!key) return "";
    if (g_lang == Language::Ukrainian) {
        if (const auto it = UK_MAP.find(key); it != UK_MAP.end()) {
            return it->second;
        }
    }
    return key;
}

std::string Get(std::string_view key) {
    if (g_lang == Language::Ukrainian) {
        if (const auto it = UK_MAP.find(key); it != UK_MAP.end()) {
            return it->second;
        }
    }
    return std::string{key};
}

} // namespace nox::i18n
