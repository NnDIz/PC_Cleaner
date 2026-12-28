const scanButton =
    document.getElementById("scanButton");

const cleanButton =
    document.getElementById("cleanButton");

const message =
    document.getElementById("message");

const status =
    document.getElementById("status");

const totalSize =
    document.getElementById("totalSize");

const totalFiles =
    document.getElementById("totalFiles");

const percent =
    document.getElementById("percent");

const heroProgressValue = document.getElementById("heroProgressValue");
const heroProgressRing = document.getElementById("heroProgressRing");
if (heroProgressValue && percent) {
    const mirrorProgress = () => {
        heroProgressValue.textContent = percent.textContent;
        const value = Math.max(0, Math.min(100, Number.parseInt(percent.textContent, 10) || 0));
        if (heroProgressRing) {
            heroProgressRing.style.background = `conic-gradient(from 25deg, var(--accent) ${value * 3.6}deg, rgba(255,255,255,.06) ${value * 3.6}deg)`;
        }
    };
    new MutationObserver(mirrorProgress).observe(percent, { childList: true, characterData: true, subtree: true });
    mirrorProgress();
}

const selectedCount =
    document.getElementById("selectedCount");

const circle =
    document.querySelector(".hero-circle");


function formatBytes(bytes)
{
    if (!bytes || bytes <= 0)
        return "0 B";

    const units = [
        "B",
        "KB",
        "MB",
        "GB",
        "TB"
    ];

    let value = bytes;
    let index = 0;

    while (
        value >= 1024 &&
        index < units.length - 1
    )
    {
        value /= 1024;
        index++;
    }

    if (index === 0)
        return `${Math.round(value)} B`;

    return `${value.toFixed(2)} ${units[index]}`;
}


function formatFiles(count)
{
    const value = Math.max(0, Math.floor(Number(count) || 0));
    const lastDigit = value % 10;
    const lastTwoDigits = value % 100;

    let word = "файлов";

    if (lastDigit === 1 && lastTwoDigits !== 11)
        word = "файл";
    else if (
        lastDigit >= 2 &&
        lastDigit <= 4 &&
        (lastTwoDigits < 12 || lastTwoDigits > 14)
    )
        word = "файла";

    return `${value} ${word}`;
}


function updateSelected()
{
    const selected =
        document.querySelectorAll(
            ".category input:checked"
        );

    selectedCount.textContent =
        `${selected.length} выбрано`;

    document.querySelectorAll(
        ".category"
    ).forEach(category =>
    {
        const checkbox =
            category.querySelector("input");

        category.classList.toggle(
            "selected",
            checkbox.checked
        );
    });

    // A changed selection invalidates the previous deep-scan result.
    if (cleanButton)
        cleanButton.disabled = true;
}


document.querySelectorAll(
    ".category input"
).forEach(input =>
{
    input.addEventListener(
        "change",
        updateSelected
    );
});


let isScanning = false;
let isQuickScanning = false;
let simpleScanPending = false;

// Serialize UI actions across simple cleanup, deep cleanup and disk analysis.
// The native operation gate remains the final safety boundary.
let activeOperation = null;
let savedOperationControls = null;

function lockOperation(kind)
{
    if (activeOperation)
        return false;

    activeOperation = kind;
    savedOperationControls = [...document.querySelectorAll("button, input, select, textarea")]
        .map(control => ({ control, disabled: control.disabled }));

    for (const { control } of savedOperationControls)
        control.disabled = true;

    // Deep scanning remains cancellable.
    if (kind === "deep-scan")
    {
        scanButton.disabled = false;
        scanButton.textContent = "Отменить";
    }
    if (kind === "disk-scan")
    {
        const cancel = document.getElementById("cancelDiskScanButton");
        if (cancel) cancel.disabled = false;
    }

    return true;
}

function unlockOperation()
{
    if (!savedOperationControls)
    {
        activeOperation = null;
        return;
    }

    for (const { control, disabled } of savedOperationControls)
        control.disabled = disabled;

    savedOperationControls = null;
    activeOperation = null;
}

scanButton.addEventListener(
    "click",
    () =>
    {
        if (isScanning)
        {
            scanButton.disabled = true;

            status.textContent =
                "Отмена...";

            message.textContent =
                "Останавливаем сканирование...";

            window.chrome.webview.postMessage(
                "cancelScan"
            );

            return;
        }

        status.textContent =
            "Сканирование...";
        simpleScanPending = false;
        if (quickCleanButton) quickCleanButton.disabled = true;

        message.textContent =
            "Проверяем выбранные категории...";

        scanButton.textContent =
            "Отменить";

        isScanning = true;

        cleanButton.disabled = true;

        const selected =
            [...document.querySelectorAll(
                ".category input:checked"
            )]
            .map(input => input.value);

        if (selected.length === 0)
        {
            message.textContent =
                "Выберите хотя бы одну категорию.";

            scanButton.textContent =
                "Проверить выбранное";

            scanButton.disabled = false;

            isScanning = false;

            cleanButton.disabled = false;

            return;
        }

        if (!lockOperation("deep-scan"))
            return;

        window.chrome.webview.postMessage(
            "scan:" +
            selected.join(",")
        );
    }
);


cleanButton.addEventListener(
    "click",
    () =>
    {
        const selected =
            [...document.querySelectorAll(
                ".category input:checked"
            )]
            .map(input => input.value);

        if (selected.length === 0)
        {
            message.textContent =
                "Выберите хотя бы одну категорию.";

            return;
        }

        status.textContent =
            "Очистка...";

        message.textContent =
            "Удаляем выбранные файлы...";

        scanButton.disabled = true;
        cleanButton.disabled = true;

        if (selected.includes("11") || selected.includes("12")) {
            const downloadCount = latestScanResults.filter(row => row && row.category === "downloads").reduce((n,row) => n + (Number(row.files)||0), 0);
            const warning = (selected.includes("11") ? "Корзина будет очищена полностью. " : "") +
                (selected.includes("12") ? "Будет удалено файлов из «Загрузок»: " + downloadCount + ". " : "") + "Продолжить?";
            if (!window.confirm(warning)) return;
        }
        if (!lockOperation("deep-clean"))
            return;

        window.chrome.webview.postMessage(
            "clean:" +
            selected.join(",")
        );
    }
);


function resetScanState(cleanAvailable = false)
{
    isScanning = false;

    scanButton.disabled = false;
    scanButton.textContent = "Проверить выбранное";

    cleanButton.disabled = !cleanAvailable;
}

function summarizeScanResults(data)
{
    const rows = Array.isArray(data?.results) ? data.results : [];
    const categoryIds = {
        userTemp: "0",
        windowsTemp: "1",
        chrome: "2",
        edge: "3",
        firefox: "4",
        opera: "5",
        operaGX: "6",
        brave: "7",
        vivaldi: "8",
        yandex: "9",
        arc: "10",
        recycleBin: "11",
        downloads: "12"
    };

    const totals = {
        totalSize: 0,
        totalFiles: 0,
        categories: []
    };

    for (const row of rows)
    {
        const size = Math.max(0, Number(row?.size) || 0);
        const files = Math.max(0, Number(row?.files) || 0);

        totals.totalSize += size;
        totals.totalFiles += files;

        const categoryId = categoryIds[row?.category];
        if (categoryId !== undefined)
        {
            const existing = totals.categories.find(item => item.category === categoryId);
            if (existing)
            {
                existing.size += size;
                existing.files += files;
            }
            else
            {
                totals.categories.push({
                    category: categoryId,
                    size,
                    files
                });
            }
        }
    }

    return totals;
}

function renderDownloadsPreview(rows)
{
    const panel = document.getElementById("downloadsPreview");
    const list = document.getElementById("downloadsPreviewList");
    if (!panel || !list) return;
    const downloads = rows.filter(row => row?.category === "downloads");
    const items = downloads.flatMap(row => Array.isArray(row.items) ? row.items : []);
    panel.hidden = !downloads.length;
    list.replaceChildren();
    if (!items.length) {
        const empty = document.createElement("div");
        empty.className = "activity-empty";
        empty.textContent = "В папке «Загрузки» не найдено доступных файлов.";
        list.append(empty);
        return;
    }
    for (const item of items) {
        const row = document.createElement("div");
        row.className = "download-preview-row";
        const path = document.createElement("span");
        path.textContent = item.path || "Файл";
        const size = document.createElement("b");
        size.textContent = formatBytes(item.size || 0);
        row.append(path, size);
        list.append(row);
    }
    if (downloads.some(row => Number(row.files) > items.length)) {
        const note = document.createElement("div");
        note.className = "activity-empty";
        note.textContent = "Показаны первые " + items.length + " файлов. Всего найдено: " + downloads.reduce((n,row)=>n+(Number(row.files)||0),0) + ".";
        list.append(note);
    }
}

let latestScanResults = [];

function handleScanResult(data)
{
    latestScanResults = Array.isArray(data.results) ? data.results : [];
    const summary = summarizeScanResults(data);

    totalSize.textContent =
        formatBytes(summary.totalSize);

    totalFiles.textContent =
        formatFiles(summary.totalFiles);

    percent.textContent = "100%";

    const angle = 360;

    circle.style.background =
        `conic-gradient(
            var(--accent) ${angle}deg,
            rgba(255,255,255,.06) ${angle}deg
        )`;

    document.querySelectorAll(".category-size").forEach(element =>
    {
        element.textContent = "0 B";
    });

    summary.categories.forEach(item =>
    {
        const element = document.querySelector(
            `[data-category="${item.category}"]`
        );

        if (element)
        {
            element.textContent = formatBytes(item.size);
        }
    });

    if (quickScanButton) { quickScanButton.disabled = false; quickScanButton.textContent = "Проверить компьютер"; }
    status.textContent = "Сканирование завершено";

    message.textContent = summary.totalSize > 0
        ? `Найдено ${formatBytes(summary.totalSize)} в ${formatFiles(summary.totalFiles)}.`
        : "Ненужных файлов не найдено.";

    if (quickCleanSize)
        quickCleanSize.textContent = formatBytes(summary.totalSize);
    if (quickCleanFiles)
        quickCleanFiles.textContent = summary.totalFiles > 0
            ? `${formatFiles(summary.totalFiles)} найдено`
            : "Ничего лишнего не найдено";

    resetScanState(summary.totalFiles > 0);
    if (quickCleanButton) quickCleanButton.disabled = !simpleScanPending || summary.totalFiles === 0;
    simpleScanPending = false;
    renderDownloadsPreview(latestScanResults);
    const recycleResult = latestScanResults.find(row => row && row.category === "recycleBin");
    const downloadsResult = latestScanResults.find(row => row && row.category === "downloads");
    const recycleInfo = document.getElementById("simpleRecycleBinInfo");
    const downloadsInfo = document.getElementById("simpleDownloadsInfo");
    if (recycleInfo) recycleInfo.textContent = recycleResult
        ? (Number(recycleResult.files)||0).toLocaleString("ru-RU") + " элементов · " + formatBytes(recycleResult.size)
        : "Включите галочку, чтобы проверить корзину";
    if (downloadsInfo) downloadsInfo.textContent = downloadsResult
        ? (Number(downloadsResult.files)||0).toLocaleString("ru-RU") + " файлов · " + formatBytes(downloadsResult.size)
        : "Включите галочку, чтобы проверить папку";

}


function handleQuickCleanResult(data)
{
    isQuickScanning = false;
    status.textContent = "Безопасная очистка завершена";

    message.textContent =
        `Освобождено ${formatBytes(data.freed)}. ` +
        `Удалено: ${formatFiles(data.deleted)}. ` +
        `Пропущено: ${formatFiles(data.skipped)}. Запустите проверку повторно для обновления результатов.`;

    if (quickScanButton)
    {
        quickScanButton.disabled = false;
        quickScanButton.textContent = "Проверить компьютер";
    }

    if (quickCleanButton)
        quickCleanButton.disabled = true;

    if (quickCleanSize)
        quickCleanSize.textContent = "0 B";

    if (quickCleanFiles)
        quickCleanFiles.textContent = "Проверка нужна после очистки";

    if (totalSize)
        totalSize.textContent = formatBytes(data.freed || 0);
    if (totalFiles)
        totalFiles.textContent = `${formatFiles(data.deleted || 0)} удалено`;
    if (percent)
        percent.textContent = "100%";
    if (circle)
        circle.style.background = "conic-gradient(var(--green) 360deg, rgba(255,255,255,.06) 360deg)";

    if (quickScanButton)
        quickScanButton.disabled = false;
}

function handleCleanResult(data)
{
    status.textContent =
        "Очистка завершена";

    message.textContent =
        `Освобождено ${formatBytes(data.freed)}. ` +
        `Удалено: ${formatFiles(data.deleted)}. ` +
        `Пропущено: ${formatFiles(data.skipped)}.`;

    scanButton.disabled = false;
    cleanButton.disabled = false;

    // Keep the completed result visible; a new scan is an explicit user action.
}


function formatDiagnosticBytes(value) {
    const n = Number(value) || 0;
    if (n <= 0) return "0 Б";
    const units = ["Б", "КБ", "МБ", "ГБ", "ТБ"];
    let v = n, i = 0;
    while (v >= 1024 && i < units.length - 1) { v /= 1024; i++; }
    return v.toFixed(i === 0 ? 0 : 1) + " " + units[i];
}

function renderDiagnostics(data) {
    const cpu = document.getElementById("diagCpu");
    const memory = document.getElementById("diagMemory");
    const disk = document.getElementById("diagDisk");
    if (cpu) cpu.textContent = Number(data.cpu).toFixed(1) + "%";
    if (memory) memory.textContent = data.memoryAvailable === false ? "—" : Number(data.memory).toFixed(0) + "%";
    if (disk) disk.textContent = data.diskAvailable === false || !data.diskTotal ? "—" : (100 * Number(data.diskUsed) / Number(data.diskTotal)).toFixed(0) + "%";
    const memDetail = document.getElementById("diagMemoryDetail");
    const diskDetail = document.getElementById("diagDiskDetail");
    if (memDetail) memDetail.textContent = data.memoryAvailable === false ? "Не удалось получить данные RAM" : formatDiagnosticBytes(data.memoryUsed) + " из " + formatDiagnosticBytes(data.memoryTotal);
    if (diskDetail) diskDetail.textContent = data.diskAvailable === false ? "Не удалось получить данные системного диска" : formatDiagnosticBytes(data.diskUsed) + " из " + formatDiagnosticBytes(data.diskTotal) + " занято на " + (data.diskDrive || "системном диске");
    const alert = document.getElementById("diagCpuAlert");
    if (alert) {
        alert.hidden = !(data.hiddenLoad);
        alert.textContent = "Высокая загрузка CPU не объясняется видимыми процессами. Примерно " + Number(data.unattributedCpu).toFixed(1) + "% общей нагрузки не удалось сопоставить обычным процессам. Возможные направления: ядро Windows, драйверы, аппаратные прерывания или защищённые процессы. Это подсказка для дальнейшей проверки, а не подтверждённая причина.";
    }
    const list = document.getElementById("diagProcesses");
    if (list) {
        list.replaceChildren();
        const processes = Array.isArray(data.processes) ? data.processes : [];
        if (!processes.length) {
            const empty = document.createElement("div"); empty.className = "activity-empty"; empty.textContent = "За интервал измерения заметной нагрузки отдельных процессов не обнаружено."; list.append(empty);
        }
        for (const process of processes) {
            const row = document.createElement("div"); row.className = "diagnostic-process";
            const name = document.createElement("div"); name.className = "diagnostic-process-name";
            const title = document.createElement("strong"); title.textContent = process.name || "Неизвестный процесс";
            const pid = document.createElement("small"); pid.textContent = "PID " + process.pid;
            name.append(title, pid);
            const value = document.createElement("b"); value.textContent = Number(process.cpu).toFixed(1) + "%";
            const bar = document.createElement("div"); bar.className = "diag-bar";
            const fill = document.createElement("i"); fill.style.width = Math.max(0, Math.min(100, Number(process.cpu))) + "%"; bar.append(fill);
            row.append(name, value, bar); list.append(row);
        }
    }
    const status = document.getElementById("diagnosticsStatus");
    if (status) status.textContent = "Проверка завершена · " + new Date().toLocaleTimeString("ru-RU");
}

document.getElementById("runDiagnosticsButton")?.addEventListener("click", () => {
    if (!lockOperation("diagnostics")) return;
    const status = document.getElementById("diagnosticsStatus");
    if (status) status.textContent = "Собираем системные показатели (около 1 секунды)…";
    window.chrome.webview.postMessage(JSON.stringify({ type: "runDiagnostics" }));
});

window.chrome.webview.addEventListener(
    "message",
    event =>
    {
        try
        {
            const data =
                typeof event.data === "string"
                    ? JSON.parse(event.data)
                    : event.data;

            switch (data.type)
            {
            case "diagnosticsStarted":
                { const status = document.getElementById("diagnosticsStatus"); if (status) status.textContent = "Измеряем нагрузку…"; }
                break;
            case "diagnosticsResult":
                unlockOperation();
                renderDiagnostics(data);
                break;
            case "diagnosticsError":
                unlockOperation();
                { const status = document.getElementById("diagnosticsStatus"); if (status) status.textContent = data.message || "Не удалось выполнить диагностику"; }
                break;
            case "scanStarted":

                status.textContent =
                    "Сканирование...";

                break;

            case "scanProgress":

                if (typeof data.percent === "number")
                {
                    const progress =
                        Math.max(
                            0,
                            Math.min(
                                100,
                                data.percent
                            )
                        );

                    percent.textContent =
                        `${progress}%`;

                    circle.style.background =
                        `conic-gradient(
                            var(--accent) ${progress * 3.6}deg,
                            rgba(255,255,255,.06) ${progress * 3.6}deg
                        )`;
                }

                status.textContent =
                    "Сканирование...";

                if (data.category)
                {
                    message.textContent =
                        `Сканируем: ${data.category}`;
                }

                break;


            case "scanCancelled":
                unlockOperation();

                status.textContent =
                    "Сканирование отменено";

                message.textContent =
                    "Сканирование остановлено пользователем.";

                resetScanState();
                simpleScanPending = false;
                if (quickScanButton) quickScanButton.disabled = false;

                break;

            case "scanResult":
                unlockOperation();

                handleScanResult(
                    data
                );

                break;
        case "quickScanProgress":
            isQuickScanning = true;

            if (quickScanButton)
            {
                quickScanButton.disabled = true;
            }

            if (quickCleanButton)
            {
                quickCleanButton.disabled = true;
            }

            if (quickCleanSize)
            {
                quickCleanSize.textContent =
                    "Проверяем...";
            }

            if (quickCleanFiles)
            {
                quickCleanFiles.textContent =
                    data.category || "Проверяем...";
            }

            if (typeof data.percent === "number")
            {
                const progress = Math.max(0, Math.min(100, data.percent));
                percent.textContent = `${progress}%`;
                circle.style.background =
                    `conic-gradient(var(--accent) ${progress * 3.6}deg, rgba(255,255,255,.06) ${progress * 3.6}deg)`;
            }

            status.textContent = "Проверяем...";

            if (data.name && quickCleanFiles)
                quickCleanFiles.textContent = data.name;

            break;

        case "quickScanResult":
                unlockOperation();
            isQuickScanning = false;

            if (quickScanButton)
            {
                quickScanButton.disabled = false;
                quickScanButton.textContent =
                    "Проверить компьютер";
            }

            if (quickCleanButton)
            {
                quickCleanButton.disabled = false;
            }

            updateQuickResult(data);

            status.textContent =
                "Быстрая проверка завершена";

            const quickSummary = summarizeScanResults(data);
            message.textContent =
                quickSummary.totalSize > 0
                    ? `Найдено ${formatBytes(quickSummary.totalSize)} в ${formatFiles(quickSummary.totalFiles)}.`
                    : "Мусор не найден.";

            break;

        case "quickScanCancelled":
                unlockOperation();
            isQuickScanning = false;

            if (quickScanButton)
            {
                quickScanButton.disabled = false;
                quickScanButton.textContent =
                    "Проверить компьютер";
            }

            if (quickCleanButton)
            {
                quickCleanButton.disabled = true;
            }

            status.textContent =
                "Проверка отменена";

            message.textContent =
                "Быстрая проверка была отменена.";

            break;

            case "cleanStarted":

                status.textContent =
                    "Очистка...";

                break;

            case "quickCleanStarted":

                status.textContent = "Быстрая очистка...";
                message.textContent = "Удаляем найденные временные файлы и кэш браузеров.";

                break;

            case "quickCleanResult":
                unlockOperation();

                handleQuickCleanResult(data);

                break;

            case "cleanResult":
                unlockOperation();

                handleCleanResult(
                    data
                );

                break;

            case "error":
                unlockOperation();

                message.textContent =
                    data.message || "Не удалось выполнить операцию.";

                status.textContent = "Операция не выполнена";
                isQuickScanning = false;
                simpleScanPending = false;
                resetScanState();

                if (quickScanButton)
                {
                    quickScanButton.disabled = false;
                    quickScanButton.textContent = "Проверить компьютер";
                }

                if (quickCleanButton)
                    quickCleanButton.disabled = true;

                break;
            }
        }
        catch (error)
        {
            console.error(error);

            message.textContent =
                "Ошибка обработки результата.";

            scanButton.disabled = false;
            cleanButton.disabled = false;
        }
    }
);


updateSelected();

//
//
// QUICK CLEAN
//

const quickCleanButton =
    document.getElementById("quickCleanButton");

const quickScanButton =
    document.getElementById("quickScanButton");

const quickCleanSize =
    document.getElementById("quickCleanSize");

const quickCleanFiles =
    document.getElementById("quickCleanFiles");

function formatQuickSize(bytes)
{
    if (!bytes || bytes <= 0)
        return "0 B";

    const units = ["B", "KB", "MB", "GB", "TB"];

    let size = Number(bytes);
    let unit = 0;

    while (size >= 1024 && unit < units.length - 1)
    {
        size /= 1024;
        unit++;
    }

    if (unit === 0)
        return Math.round(size) + " B";

    return size.toFixed(1) + " " + units[unit];
}

function updateQuickResult(data)
{
    const summary = summarizeScanResults(data);
    const totalBytes = summary.totalSize;
    const fileCount = summary.totalFiles;

    if (quickCleanSize)
        quickCleanSize.textContent = formatQuickSize(totalBytes);

    if (quickCleanFiles)
        quickCleanFiles.textContent = fileCount > 0
            ? `${formatFiles(fileCount)} можно безопасно очистить`
            : "Ничего лишнего не найдено";

    if (quickCleanButton)
        quickCleanButton.disabled = fileCount === 0;

    if (totalSize)
        totalSize.textContent = formatQuickSize(totalBytes);
    if (totalFiles)
        totalFiles.textContent = fileCount > 0
            ? `${formatFiles(fileCount)} найдено`
            : "Запустите проверку";
    if (percent)
        percent.textContent = "100%";
    if (circle)
        circle.style.background = "conic-gradient(var(--accent) 360deg, rgba(255,255,255,.06) 0deg)";
}

if (quickScanButton)
{
    quickScanButton.addEventListener(
        "click",
        function()
        {
            status.textContent =
                "Быстрая проверка...";

            message.textContent =
                "Ищем безопасный мусор на компьютере...";

            quickScanButton.disabled = true;
            simpleScanPending = true;
            if (cleanButton) cleanButton.disabled = true;

            if (quickCleanButton)
                quickCleanButton.disabled = true;

            if (quickCleanSize)
                quickCleanSize.textContent = "Проверяем...";

            if (quickCleanFiles)
                quickCleanFiles.textContent =
                    "Идёт сканирование";

            const selected = ["0", "1"];
            if (document.getElementById("simpleRecycleBin")?.checked) selected.push("11");
            if (document.getElementById("simpleDownloads")?.checked) selected.push("12");
            if (!lockOperation("quick-scan"))
                return;
            window.chrome.webview.postMessage("scan:" + selected.join(","));
        }
    );
}

["simpleRecycleBin", "simpleDownloads"].forEach(id => {
    document.getElementById(id)?.addEventListener("change", () => {
        if (quickCleanButton) quickCleanButton.disabled = true;
        latestScanResults = [];
        const panel = document.getElementById("downloadsPreview");
        if (panel) panel.hidden = true;
        message.textContent = "Настройки изменены. Запустите проверку повторно.";
    });
});

if (quickCleanButton)
{
    quickCleanButton.addEventListener(
        "click",
        function()
        {
            status.textContent =
                "Очистка...";

            message.textContent =
                "Удаляем найденный мусор...";

            quickCleanButton.disabled = true;

            const selected = ["0", "1"];
            const recycle = document.getElementById("simpleRecycleBin")?.checked;
            const downloads = document.getElementById("simpleDownloads")?.checked;
            if (recycle) selected.push("11");
            if (downloads) selected.push("12");
            const downloadCount = latestScanResults.filter(row => row && row.category === "downloads").reduce((n,row) => n + (Number(row.files)||0), 0);
            const warning = "Будут удалены найденные временные файлы" + (recycle ? ", вся корзина" : "") + (downloads ? " и выбранные файлы из папки «Загрузки» (" + downloadCount + " элементов)" : "") + ". Продолжить?";
            if (!window.confirm(warning)) { quickCleanButton.disabled = false; return; }
            if (!lockOperation("quick-clean"))
                return;
            window.chrome.webview.postMessage("clean:" + selected.join(","));
        }
    );
}




/* Simple / advanced workspace navigation */
function setWorkspaceMode(mode)
{
    const advanced = mode === "advanced";
    const disk = mode === "disk";
    const diagnostics = mode === "diagnostics";
    const settings = mode === "settings";
    const overviewPanel = document.getElementById("overviewPanel");
    const advancedPanel = document.getElementById("advancedPanel");
    const diskPanel = document.getElementById("diskPanel");
    const settingsPanel = document.getElementById("settingsPanel");
    const diagnosticsPanel = document.getElementById("diagnosticsPanel");
    const simpleButton = document.getElementById("simpleModeToggle");
    const advancedButton = document.getElementById("advancedModeToggle");
    const diskButton = document.getElementById("diskAnalyzerToggle");
    const settingsButton = document.getElementById("settingsModeToggle");
    const diagnosticsButton = document.getElementById("diagnosticsToggle");
    const pageTitle = document.getElementById("pageTitle");
    const pageDescription = document.getElementById("pageDescription");

    overviewPanel.hidden = advanced || disk || diagnostics || settings;
    advancedPanel.hidden = !advanced;
    if (diskPanel) diskPanel.hidden = !disk;
    if (settingsPanel) settingsPanel.hidden = !settings;
    if (diagnosticsPanel) diagnosticsPanel.hidden = !diagnostics;
    simpleButton.classList.toggle("active", !advanced && !disk && !diagnostics && !settings);
    advancedButton.classList.toggle("active", advanced);
    if (diskButton) diskButton.classList.toggle("active", disk);
    if (settingsButton) settingsButton.classList.toggle("active", settings);
    if (diagnosticsButton) diagnosticsButton.classList.toggle("active", diagnostics);
    simpleButton.toggleAttribute("aria-current", !advanced && !disk && !diagnostics && !settings);
    advancedButton.toggleAttribute("aria-current", advanced);
    if (diskButton) diskButton.toggleAttribute("aria-current", disk);
    if (settingsButton) settingsButton.toggleAttribute("aria-current", settings);
    if (diagnosticsButton) diagnosticsButton.toggleAttribute("aria-current", diagnostics);

    pageTitle.textContent = settings ? "Настройки" : diagnostics ? "Диагностика ПК" : disk ? "Анализатор дисков" : advanced ? "Глубокая очистка" : "Общая очистка";
    pageDescription.textContent = settings
        ? "Настройте внешний вид программы под себя."
        : diagnostics
            ? "Найдём, что нагружает компьютер, и проверим, объясняют ли процессы общую загрузку."
        : disk
            ? "Изучайте, чем занято пространство на дисках и отдельных папках."
            : advanced
                ? "Точный контроль категорий и результатов. Выбирайте только то, назначение чего понимаете."
                : "Проверяем только временные файлы. Корзина и загрузки — по отдельной галочке.";
}

document.getElementById("simpleModeToggle")?.addEventListener("click", () => setWorkspaceMode("simple"));
document.getElementById("advancedModeToggle")?.addEventListener("click", () => setWorkspaceMode("advanced"));
document.getElementById("diskAnalyzerToggle")?.addEventListener("click", () => { setWorkspaceMode("disk"); window.chrome.webview.postMessage(JSON.stringify({type:"getDrives"})); });
document.getElementById("settingsModeToggle")?.addEventListener("click", () => setWorkspaceMode("settings"));
document.getElementById("diagnosticsToggle")?.addEventListener("click", () => setWorkspaceMode("diagnostics"));
document.getElementById("openAdvancedButton")?.addEventListener("click", () => setWorkspaceMode("advanced"));

setWorkspaceMode("simple");

/* GitHub Releases updater */
const checkUpdatesButton = document.getElementById("checkUpdatesButton");
const downloadUpdateButton = document.getElementById("downloadUpdateButton");
const updateStatus = document.getElementById("updateStatus");
const updateNotes = document.getElementById("updateNotes");
const updateState = document.getElementById("updateState");
const updateStateLabel = document.getElementById("updateStateLabel");

const appVersion = window.PC_CLEANER_VERSION || "unknown";
document.querySelectorAll(".brand-version").forEach(element => { element.textContent = appVersion; });
document.querySelectorAll(".update-version").forEach(element => { element.textContent = "VERSION " + appVersion; });
if (updateStatus) updateStatus.textContent = "Текущая версия: " + appVersion;

let availableUpdateUrl = "";
let availableChecksumUrl = "";

function setUpdateState(state, label) {
    if (updateState) {
        updateState.dataset.state = state;
    }

    if (updateStateLabel) {
        updateStateLabel.textContent = label;
    }
}

function requestUpdateCheck(automatic = false) {
    if (checkUpdatesButton) {
        checkUpdatesButton.disabled = true;
    }

    if (updateStatus) {
        updateStatus.textContent = automatic
            ? "Автоматически проверяем обновления..."
            : "Проверяем наличие новой версии...";
    }

    if (updateNotes) {
        updateNotes.textContent = "Связываемся с GitHub Releases и сравниваем версии.";
    }

    setUpdateState("checking", "Проверяем GitHub");

    if (downloadUpdateButton) {
        downloadUpdateButton.hidden = true;
        downloadUpdateButton.disabled = false;
    }

    window.chrome.webview.postMessage(
        JSON.stringify({ type: "checkUpdates" })
    );
}

checkUpdatesButton?.addEventListener("click", () => requestUpdateCheck(false));

// Проверяем обновления при каждом запуске. Ошибка сети не блокирует работу очистки.
requestUpdateCheck(true);

downloadUpdateButton?.addEventListener("click", () => {
    if (!availableUpdateUrl) {
        return;
    }

    downloadUpdateButton.disabled = true;

    if (updateStatus) {
        updateStatus.textContent = "Подготавливаем загрузку обновления...";
    }

    setUpdateState("installing", "Подготовка установки");

    window.chrome.webview.postMessage(
        JSON.stringify({
            type: "downloadUpdate",
            url: availableUpdateUrl,
            checksumUrl: availableChecksumUrl
        })
    );
});

window.chrome.webview.addEventListener("message", event => {
    let data;

    try {
        data = typeof event.data === "string"
            ? JSON.parse(event.data)
            : event.data;
    } catch (_) {
        return;
    }

    if (!data?.type?.startsWith("update")) {
        return;
    }

    if (checkUpdatesButton) {
        checkUpdatesButton.disabled = false;
    }

    if (data.type === "updateUpToDate") {
        availableUpdateUrl = "";
        availableChecksumUrl = "";

        if (updateStatus) {
            updateStatus.textContent =
                "Установлена последняя версия " + data.version;
        }

        if (updateNotes) {
            updateNotes.textContent =
                "Обновления не требуются. Все функции приложения актуальны.";
        }

        setUpdateState("current", "Последняя версия");
    }

    if (data.type === "updateAvailable") {
        availableUpdateUrl = data.url || "";
        availableChecksumUrl = data.checksumUrl || "";

        if (updateStatus) {
            updateStatus.textContent =
                "Доступна новая версия " + data.version;
        }

        if (updateNotes) {
            updateNotes.textContent =
                data.notes || "Вышло обновление PC Cleaner.";
        }

        if (downloadUpdateButton) {
            downloadUpdateButton.hidden = !availableUpdateUrl || !availableChecksumUrl;
            downloadUpdateButton.disabled = false;
        }

        setUpdateState("available", "Доступно обновление");
    }

    if (data.type === "updateCheckError") {
        availableUpdateUrl = "";
        availableChecksumUrl = "";

        if (downloadUpdateButton) {
            downloadUpdateButton.hidden = true;
            downloadUpdateButton.disabled = false;
        }

        if (updateStatus) {
            updateStatus.textContent =
                data.message || "Не удалось проверить обновления.";
        }

        if (updateNotes) {
            updateNotes.textContent =
                "Проверьте подключение к интернету и повторите попытку.";
        }

        setUpdateState("error", "Проверка не удалась");
    }

    if (data.type === "updateDownloadStarted") {
        if (updateStatus) {
            updateStatus.textContent =
                "Скачиваем пакет и готовим перезапуск приложения...";
        }

        if (updateNotes) {
            updateNotes.textContent =
                "Не закрывайте приложение вручную. Оно закроется автоматически перед установкой.";
        }

        setUpdateState("installing", "Идёт установка");
    }

    if (data.type === "updateDownloadError") {
        if (updateStatus) {
            updateStatus.textContent =
                data.message || "Не удалось загрузить или установить обновление.";
        }

        if (updateNotes) {
            updateNotes.textContent =
                "Текущая версия не была заменена. Можно безопасно повторить попытку.";
        }

        if (downloadUpdateButton) {
            downloadUpdateButton.hidden = false;
            downloadUpdateButton.disabled = false;
        }

        setUpdateState("error", "Ошибка установки");
    }
});


/* Operation telemetry and local cleanup history */
(() => {
    const $ = id => document.getElementById(id);
    const state = $('activityState'), title = $('activityTitle'), detail = $('activityDetail');
    const percent = $('activityPercent'), bar = $('activityBar'), count = $('activityCount');
    const freed = $('activityFreed'), log = $('activityLog'), history = $('operationHistory');
    const HISTORY_KEY = 'pc-cleaner-operation-history-v1';
    let active = null;
    let logRows = [];
    const names = { userTemp:'Временные файлы пользователя', windowsTemp:'Временные файлы Windows', chrome:'Google Chrome', edge:'Microsoft Edge', firefox:'Mozilla Firefox', opera:'Opera', operaGX:'Opera GX', brave:'Brave', vivaldi:'Vivaldi', yandex:'Яндекс Браузер', arc:'Arc', recycleBin:'Корзина', downloads:'Папка «Загрузки»' };
    const fmt = n => { n=Number(n)||0; const u=['Б','КБ','МБ','ГБ','ТБ']; let i=0; while(n>=1024&&i<u.length-1){n/=1024;i++;} return (i? n.toFixed(1):Math.round(n))+' '+u[i]; };
    const readHistory = () => { try { return JSON.parse(localStorage.getItem(HISTORY_KEY)||'[]').slice(0,30); } catch { return []; } };
    function renderHistory(){
        const rows=readHistory(); history.innerHTML='';
        if(!rows.length){history.innerHTML='<div class="activity-empty">История появится после первой операции.</div>';return;}
        rows.forEach(row=>{
            const el=document.createElement('div');el.className='history-row';
            const left=document.createElement('div');
            const strong=document.createElement('strong');strong.textContent=row.label;
            const small=document.createElement('small');small.textContent=row.date+' · '+row.deleted+' удалено · '+row.skipped+' пропущено';
            left.append(strong,small);
            if(Array.isArray(row.deletedItems)&&row.deletedItems.length){
                const details=document.createElement('details');
                const summary=document.createElement('summary');summary.textContent='Показать удалённые файлы ('+row.deletedItems.length+')'+(row.deletedItemsTruncated?' — показана часть списка':'');
                const list=document.createElement('div');list.className='deleted-file-list';
                row.deletedItems.forEach(path=>{const item=document.createElement('div');item.textContent=path;list.append(item);});
                details.append(summary,list);left.append(details);
            }
            const right=document.createElement('b');right.textContent=row.ok?fmt(row.freed):'Ошибка';
            right.className=row.ok?'history-success':'history-error';
            el.append(left,right);history.append(el);
        });
    }
    function addLog(message,kind='info'){const row=document.createElement('div');row.className='activity-log-row '+kind;const dot=document.createElement('i');const text=document.createElement('span');text.textContent=message;row.append(dot,text);log.prepend(row);while(log.children.length>8)log.lastElementChild.remove();}
    function begin(kind){active={kind,started:Date.now(),freed:0,deleted:0,skipped:0};logRows=[];log.innerHTML='';state.textContent=kind==='clean'?'Очистка выполняется':'Проверка выполняется';state.dataset.state='running';title.textContent=kind==='clean'?'Удаляем найденные файлы':'Проверяем выбранные расположения';detail.textContent='Подготавливаем операцию…';percent.textContent='0%';bar.style.width='0%';count.textContent='Файлы: подготовка';freed.textContent='Освобождено: 0 Б';addLog('Операция запущена');}
    function progress(data,kind){if(!active||active.kind!==kind)begin(kind);const p=Math.max(0,Math.min(100,Number(data.percent)||0));percent.textContent=p+'%';bar.style.width=p+'%';const name=names[data.category]||data.name||'Текущий этап';title.textContent=kind==='clean'?'Очистка: '+name:'Проверка: '+name;detail.textContent=data.name&&data.name!==name?data.name:(kind==='clean'?'Удаляем только разрешённые временные файлы и кэш.':'Подсчитываем объём безопасных для удаления данных.');if(Number.isFinite(data.processed)&&Number.isFinite(data.total))count.textContent='Обработано: '+data.processed.toLocaleString('ru-RU')+' / '+data.total.toLocaleString('ru-RU');if(logRows[logRows.length-1]!==name){logRows.push(name);addLog((kind==='clean'?'Очистка: ':'Проверка: ')+name);} }
    function finish(data,kind,ok=true){if(!active)begin(kind);const a=active;a.freed=Number(data.freed)||0;a.deleted=Number(data.deleted)||0;a.skipped=Number(data.skipped)||0;state.textContent=ok?(kind==='clean'?'Завершено':'Проверка завершена'):'Не выполнено';state.dataset.state=ok?'done':'error';title.textContent=ok?(kind==='clean'?'Очистка завершена':'Проверка завершена'):'Операция завершилась с ошибкой';detail.textContent=kind==='clean'?'Удалено '+a.deleted.toLocaleString('ru-RU')+' · пропущено '+a.skipped.toLocaleString('ru-RU'):'Найдено данных: '+(Number(data.totalSize)||0)+' Б';percent.textContent=ok?'100%':'—';bar.style.width=ok?'100%':'0%';count.textContent=kind==='clean'?'Удалено: '+a.deleted+' · пропущено: '+a.skipped:'Найдено: '+(Number(data.totalFiles)||0)+' файлов';freed.textContent='Освобождено: '+fmt(a.freed);addLog(ok?'Операция завершена':'Операция не выполнена',ok?'success':'error');if(kind==='clean'){const rows=readHistory();rows.unshift({label:a.kind==='clean'?'Очистка':'Быстрая очистка',date:new Date().toLocaleString('ru-RU'),freed:a.freed,deleted:a.deleted,skipped:a.skipped,deletedItems:Array.isArray(data.deletedItems)?data.deletedItems:[],deletedItemsTruncated:!!data.deletedItemsTruncated,ok});localStorage.setItem(HISTORY_KEY,JSON.stringify(rows.slice(0,30)));renderHistory();}active=null;}
    const originalAdd=window.chrome.webview.addEventListener.bind(window.chrome.webview);
    originalAdd('message',event=>{let d;try{d=typeof event.data==='string'?JSON.parse(event.data):event.data;}catch{return;}if(!d?.type)return;if(d.type==='scanStarted'||d.type==='quickScanStarted')begin('scan');if(d.type==='cleanStarted'||d.type==='quickCleanStarted')begin('clean');if(d.type==='scanProgress'||d.type==='quickScanProgress')progress(d,'scan');if(d.type==='cleanProgress'||d.type==='quickCleanProgress')progress(d,'clean');if(d.type==='scanResult'||d.type==='quickScanResult'){const total=(d.results||[]).reduce((s,r)=>s+(Number(r.size)||0),0),files=(d.results||[]).reduce((s,r)=>s+(Number(r.files)||0),0);finish({totalSize:total,totalFiles:files},'scan');}if(d.type==='cleanResult'||d.type==='quickCleanResult')finish(d,'clean');if(d.type==='error')finish({},active?.kind||'clean',false);});
    $('clearHistoryButton')?.addEventListener('click',()=>{localStorage.removeItem(HISTORY_KEY);renderHistory();});renderHistory();
})();

/* Read-only disk and folder explorer. Hidden/system entries are included by default. */
(() => {
    const select = document.getElementById("driveSelect");
    const scan = document.getElementById("scanDriveButton");
    const pick = document.getElementById("pickFolderButton");
    const cancel = document.getElementById("cancelDiskScanButton");
    const folderLabel = document.getElementById("selectedFolderPath");
    const includeHidden = document.getElementById("includeHiddenFolders");
    const clearFolder = document.getElementById("clearFolderButton");
    if (!select || !scan) return;

    const fmt = n => formatBytes(Number(n)||0);
    let selectedFolder = "";

    function requestDrives() {
        select.innerHTML = '<option value="">Загрузка списка дисков…</option>';
        window.chrome.webview.postMessage(JSON.stringify({type:"getDrives"}));
    }
    function targetPath() { return selectedFolder || select.value; }
    function showTarget() {
        folderLabel.textContent = selectedFolder || (select.value ? select.value + "\\\\" : "Выберите диск или папку");
    }

    select.addEventListener("change", () => {
        selectedFolder = "";
        showTarget();
    });
    pick?.addEventListener("click", () => {
        window.chrome.webview.postMessage(JSON.stringify({type:"pickFolder"}));
    });
    clearFolder?.addEventListener("click", () => {
        selectedFolder = "";
        showTarget();
    });
    scan.addEventListener("click", () => {
        const target = targetPath();
        if (!target || !lockOperation("disk-scan")) return;
        scan.disabled = true;
        scan.textContent = "Сканирование…";
        cancel.disabled = false;
        document.getElementById("diskFolders").textContent = "Обходим папки и файлы…";
        document.getElementById("diskLargestFiles").textContent = "Сканирование…";
        document.getElementById("activityState").textContent = "Сканирование";
        document.getElementById("activityState").dataset.state = "running";
        document.getElementById("activityTitle").textContent = "Анализ: " + target;
        document.getElementById("activityDetail").textContent = includeHidden?.checked
            ? "Учитываем обычные, скрытые и системные папки."
            : "Сканируем обычные папки; скрытые и системные пропускаются.";
        document.getElementById("activityPercent").textContent = "…";
        document.getElementById("activityBar").style.width = "0%";
        document.getElementById("activityCount").textContent = "Подготовка обхода…";
        window.chrome.webview.postMessage(JSON.stringify({
            type:"scanDrive",
            path:target,
            includeHidden:!!includeHidden?.checked
        }));
    });
    cancel?.addEventListener("click", () => {
        cancel.disabled = true;
        cancel.textContent = "Останавливаем…";
        window.chrome.webview.postMessage(JSON.stringify({type:"cancelDiskScan"}));
    });

    window.chrome.webview.addEventListener("message", event => {
        let data;
        try { data = typeof event.data === "string" ? JSON.parse(event.data) : event.data; }
        catch { return; }
        if (!data?.type) return;

        if (data.type === "driveList") {
            select.replaceChildren();
            for (const drive of data.drives || []) {
                const option = document.createElement("option");
                option.value = drive.path;
                option.textContent = drive.path + " — " + drive.type + " · свободно " + fmt(drive.free) + " / " + fmt(drive.total);
                select.append(option);
            }
            if (!select.options.length) {
                const option = document.createElement("option");
                option.textContent = "Диски не найдены";
                option.value = "";
                select.append(option);
            }
            showTarget();
        }
        if (data.type === "folderPicked") {
            selectedFolder = data.path || "";
            showTarget();
        }
        if (data.type === "driveScanStarted") {
            document.getElementById("diskFiles").textContent = "Сканирование…";
            document.getElementById("diskBytes").textContent = "—";
            document.getElementById("diskRoot").textContent = targetPath();
        }
        if (data.type === "driveScanProgress") {
            document.getElementById("diskFiles").textContent = Number(data.files||0).toLocaleString("ru-RU");
            document.getElementById("diskBytes").textContent = fmt(data.bytes);
            document.getElementById("activityCount").textContent =
                "Обработано файлов: " + Number(data.files||0).toLocaleString("ru-RU") + " · " + fmt(data.bytes);
            document.getElementById("activityDetail").textContent = "Читаем доступные каталоги и метаданные файлов.";
        }
        if (data.type === "driveScanResult") {
            unlockOperation();
            scan.disabled = false;
            scan.textContent = "Сканировать выбранное";
            cancel.disabled = true;
            cancel.textContent = "Остановить";
            document.getElementById("diskFiles").textContent = Number(data.files||0).toLocaleString("ru-RU");
            document.getElementById("diskBytes").textContent = fmt(data.bytes);
            document.getElementById("diskRoot").textContent = data.root || targetPath();
            const folders = document.getElementById("diskFolders");
            folders.replaceChildren();
            for (const item of data.folders || []) {
                const row = document.createElement("div");
                row.className = "disk-result-row" + (item.protected ? " disk-protected" : "");
                const name = document.createElement("span");
                name.textContent = item.name;
                name.title = item.purpose || item.name;
                const size = document.createElement("b");
                size.textContent = fmt(item.bytes);
                if (item.protected) row.title = item.purpose || "Системная папка — удаление запрещено";
                row.append(name,size);
                folders.append(row);
            }
            const files = document.getElementById("diskLargestFiles");
            files.replaceChildren();
            for (const item of data.largestFiles || []) {
                const row = document.createElement("div");
                row.className = "disk-result-row";
                const name = document.createElement("span");
                name.textContent = item.path;
                name.title = item.path;
                const size = document.createElement("b");
                size.textContent = fmt(item.bytes);
                row.append(name,size);
                files.append(row);
            }
            if (!folders.children.length) folders.textContent = "Папки не найдены или недоступны.";
            if (!files.children.length) files.textContent = "Файлы не найдены.";
            document.getElementById("activityState").textContent = "Завершено";
            document.getElementById("activityState").dataset.state = "done";
            document.getElementById("activityTitle").textContent = "Анализ завершён";
            document.getElementById("activityDetail").textContent = "Проверены все доступные элементы выбранного пути.";
            document.getElementById("activityPercent").textContent = "100%";
            document.getElementById("activityBar").style.width = "100%";
            document.getElementById("activityCount").textContent =
                Number(data.files||0).toLocaleString("ru-RU") + " файлов · " + fmt(data.bytes);
        }
        if (data.type === "driveScanCancelled") {
            unlockOperation();
            scan.disabled = false;
            scan.textContent = "Сканировать выбранное";
            cancel.disabled = true;
            cancel.textContent = "Остановить";
            document.getElementById("activityState").textContent = "Остановлено";
            document.getElementById("activityState").dataset.state = "done";
            document.getElementById("activityTitle").textContent = "Сканирование остановлено";
            document.getElementById("activityDetail").textContent = "Частичные результаты не сохранены.";
            document.getElementById("activityPercent").textContent = "—";
        }
        if (data.type === "error") {
            unlockOperation();
            scan.disabled = false;
            scan.textContent = "Сканировать выбранное";
            cancel.disabled = true;
            cancel.textContent = "Остановить";
        }
    });
    requestDrives();
    showTarget();
})();

/* Persistent visual customization */
(() => {
    const root = document.documentElement;
    const key = "pc-cleaner-appearance-v1";
    const defaults = {accent:"violet",density:"comfortable",motion:true};
    const accentChoices = [...document.querySelectorAll("[data-accent]")];
    const densityChoices = [...document.querySelectorAll("[data-density]")];
    const motion = document.getElementById("motionSetting");

    function apply(config, persist=true) {
        const value = {...defaults,...config};
        root.dataset.accent = value.accent;
        root.dataset.density = value.density;
        root.dataset.motion = value.motion ? "on" : "off";
        accentChoices.forEach(button => button.classList.toggle("active",button.dataset.accent===value.accent));
        densityChoices.forEach(button => button.classList.toggle("active",button.dataset.density===value.density));
        if (motion) motion.checked = !!value.motion;
        if (persist) localStorage.setItem(key,JSON.stringify(value));
    }
    let saved = defaults;
    try { saved = {...defaults,...JSON.parse(localStorage.getItem(key)||"{}")}; } catch {}
    apply(saved,false);
    accentChoices.forEach(button => button.addEventListener("click",()=>apply({...saved,accent:button.dataset.accent})));
    densityChoices.forEach(button => button.addEventListener("click",()=>apply({...saved,density:button.dataset.density})));
    motion?.addEventListener("change",()=>apply({...saved,motion:motion.checked}));
    document.getElementById("resetAppearanceButton")?.addEventListener("click",()=>{apply(defaults);saved={...defaults};});
    const sync = () => { saved = {accent:root.dataset.accent||"violet",density:root.dataset.density||"comfortable",motion:root.dataset.motion!=="off"}; };
    accentChoices.forEach(button => button.addEventListener("click",sync));
    densityChoices.forEach(button => button.addEventListener("click",sync));
    motion?.addEventListener("change",sync);
})();

/* The progress rings are real shortcuts, not decorative meters. */
(() => {
    const start = () => {
        if (typeof activeOperation !== "undefined" && activeOperation) return;
        document.getElementById("quickScanButton")?.click();
    };
    document.getElementById("heroProgressRing")?.addEventListener("click",start);
    document.getElementById("summaryProgressAction")?.addEventListener("click",start);
})();
