#include <iostream>
#include <cstdlib>
#include <windows.h>
#include <filesystem>

namespace fs = std::filesystem;

int main()
{
    SetConsoleOutputCP(CP_UTF8);

    const char* tempPath = std::getenv("TEMP");

    if (tempPath == nullptr)
    {
        std::cout << "Не удалось найти TEMP.\n";
        return 1;
    }

    fs::path tempFolder = tempPath;

    std::uintmax_t totalSize = 0;
    int fileCount = 0;

    std::cout << "Сканирование:\n";
    std::cout << tempFolder << "\n\n";

    try
    {
        for (const auto& entry : fs::recursive_directory_iterator(
            tempFolder,
            fs::directory_options::skip_permission_denied))
        {
            if (entry.is_regular_file())
            {
                try
                {
                    totalSize += entry.file_size();
                    fileCount++;
                }
                catch (...)
                {
                    // Не удалось получить размер файла
                }
            }
        }
    }
    catch (const fs::filesystem_error& e)
    {
        std::cout << "Ошибка при сканировании: "
                  << e.what() << "\n";
    }

    double sizeMB = static_cast<double>(totalSize) / 1024 / 1024;
    double sizeGB = sizeMB / 1024;

    std::cout << "Сканирование завершено.\n\n";
    std::cout << "Найдено файлов: " << fileCount << "\n";
    std::cout << "Общий размер: " << sizeMB << " MB\n";
    std::cout << "Или: " << sizeGB << " GB\n";

    return 0;
}