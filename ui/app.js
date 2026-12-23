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

// One UI-wide lock covers every scan/cleanup mode. The native layer also
// rejects overlapping operations; this lock prevents confusing user actions.
let activeOperation = null;
let savedControlStates = null;

function lockOperation(kind)
{
    if (activeOperation)
        return false;

    activeOperation = kind;
    savedControlStates = [...document.querySelectorAll("button, input, select, textarea")]
        .map(control => ({ control, disabled: control.disabled }));

    for (const { control } of savedControlStates)
        control.disabled = true;

    // A deep scan remains cancellable while every other action is locked.
    if (kind === "deep-scan")
    {
        scanButton.disabled = false;
        scanButton.textContent = "Отменить";
    }

    return true;
}

function unlockOperation()
{
    if (!savedControlStates)
    {
        activeOperation = null;
        return;
    }

    for (const { control, disabled } of savedControlStates)
        control.disabled = disabled;

    savedControlStates = null;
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

        if (!lockOperation("deep-scan"))
            return;

        status.textContent =
            "Сканирование...";

        message.textContent =
            "Проверяем временные файлы и кэши браузеров...";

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

            unlockOperation();
            cleanButton.disabled = false;

            return;
        }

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

        if (!lockOperation("deep-clean"))
            return;

        status.textContent =
            "Очистка...";

        message.textContent =
            "Удаляем выбранные файлы...";

        scanButton.disabled = true;
        cleanButton.disabled = true;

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
        recycleBin: "11"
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

function handleScanResult(data)
{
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
}


function handleQuickCleanResult(data)
{
    unlockOperation();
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
    unlockOperation();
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

                break;

            case "scanResult":

                unlockOperation();
                handleScanResult(
                    data
                );

                break;
        case "quickScanStarted":
        case "quickScanProgress":
            if (!activeOperation)
                lockOperation("quick-scan");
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

                if (!activeOperation)
                    lockOperation("deep-clean");
                status.textContent =
                    "Очистка...";

                break;

            case "quickCleanStarted":

                if (!activeOperation)
                    lockOperation("quick-clean");
                status.textContent = "Быстрая очистка...";
                message.textContent = "Удаляем найденные временные файлы и кэш браузеров.";

                break;

            case "quickCleanResult":

                handleQuickCleanResult(data);

                break;

            case "cleanResult":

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
            if (!lockOperation("quick-scan"))
                return;

            status.textContent =
                "Быстрая проверка...";

            message.textContent =
                "Ищем безопасный мусор на компьютере...";

            quickScanButton.disabled = true;

            if (quickCleanButton)
                quickCleanButton.disabled = true;

            if (quickCleanSize)
                quickCleanSize.textContent = "Проверяем...";

            if (quickCleanFiles)
                quickCleanFiles.textContent =
                    "Идёт сканирование";

            window.chrome.webview.postMessage(
                "quickScan"
            );
        }
    );
}

if (quickCleanButton)
{
    quickCleanButton.addEventListener(
        "click",
        function()
        {
            if (!lockOperation("quick-clean"))
                return;

            status.textContent =
                "Очистка...";

            message.textContent =
                "Удаляем найденный мусор...";

            quickCleanButton.disabled = true;

            window.chrome.webview.postMessage(
                "quickClean"
            );
        }
    );
}




/* Simple / advanced workspace navigation */
function setWorkspaceMode(mode)
{
    const advanced = mode === "advanced";
    const overviewPanel = document.getElementById("overviewPanel");
    const advancedPanel = document.getElementById("advancedPanel");
    const simpleButton = document.getElementById("simpleModeToggle");
    const advancedButton = document.getElementById("advancedModeToggle");
    const pageTitle = document.getElementById("pageTitle");
    const pageDescription = document.getElementById("pageDescription");

    overviewPanel.hidden = advanced;
    advancedPanel.hidden = !advanced;
    simpleButton.classList.toggle("active", !advanced);
    advancedButton.classList.toggle("active", advanced);
    simpleButton.toggleAttribute("aria-current", !advanced);
    advancedButton.toggleAttribute("aria-current", advanced);

    pageTitle.textContent = advanced
        ? "Глубокая очистка"
        : "Добро пожаловать в PC Cleaner";
    pageDescription.textContent = advanced
        ? "Точный контроль категорий и результатов. Выбирайте только то, назначение чего понимаете."
        : "Найдём временные файлы и поможем освободить место — без сложных настроек.";
}

document.getElementById("simpleModeToggle")?.addEventListener("click", () => setWorkspaceMode("simple"));
document.getElementById("advancedModeToggle")?.addEventListener("click", () => setWorkspaceMode("advanced"));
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
    const names = { userTemp:'Временные файлы пользователя', windowsTemp:'Временные файлы Windows', chrome:'Google Chrome', edge:'Microsoft Edge', firefox:'Mozilla Firefox', opera:'Opera', operaGX:'Opera GX', brave:'Brave', vivaldi:'Vivaldi', yandex:'Яндекс Браузер', arc:'Arc', recycleBin:'Корзина' };
    const fmt = n => { n=Number(n)||0; const u=['Б','КБ','МБ','ГБ','ТБ']; let i=0; while(n>=1024&&i<u.length-1){n/=1024;i++;} return (i? n.toFixed(1):Math.round(n))+' '+u[i]; };
    const readHistory = () => { try { return JSON.parse(localStorage.getItem(HISTORY_KEY)||'[]').slice(0,30); } catch { return []; } };
    function renderHistory(){ const rows=readHistory(); history.innerHTML=''; if(!rows.length){history.innerHTML='<div class="activity-empty">История появится после первой операции.</div>';return;} rows.forEach(row=>{const el=document.createElement('div');el.className='history-row';const left=document.createElement('div');const strong=document.createElement('strong');strong.textContent=row.label;const small=document.createElement('small');small.textContent=row.date+' · '+row.deleted+' удалено · '+row.skipped+' пропущено';left.append(strong,small);const right=document.createElement('b');right.textContent=row.ok?fmt(row.freed):'Ошибка';right.className=row.ok?'history-success':'history-error';el.append(left,right);history.append(el);}); }
    function addLog(message,kind='info'){const row=document.createElement('div');row.className='activity-log-row '+kind;const dot=document.createElement('i');const text=document.createElement('span');text.textContent=message;row.append(dot,text);log.prepend(row);while(log.children.length>8)log.lastElementChild.remove();}
    function begin(kind){active={kind,started:Date.now(),freed:0,deleted:0,skipped:0};logRows=[];log.innerHTML='';state.textContent=kind==='clean'?'Очистка выполняется':'Проверка выполняется';state.dataset.state='running';title.textContent=kind==='clean'?'Удаляем найденные файлы':'Проверяем выбранные расположения';detail.textContent='Подготавливаем операцию…';percent.textContent='0%';bar.style.width='0%';count.textContent='Файлы: подготовка';freed.textContent='Освобождено: 0 Б';addLog('Операция запущена');}
    function progress(data,kind){if(!active||active.kind!==kind)begin(kind);const p=Math.max(0,Math.min(100,Number(data.percent)||0));percent.textContent=p+'%';bar.style.width=p+'%';const name=names[data.category]||data.name||'Текущий этап';title.textContent=kind==='clean'?'Очистка: '+name:'Проверка: '+name;detail.textContent=data.name&&data.name!==name?data.name:(kind==='clean'?'Удаляем только разрешённые временные файлы и кэш.':'Подсчитываем объём безопасных для удаления данных.');if(Number.isFinite(data.processed)&&Number.isFinite(data.total))count.textContent='Обработано: '+data.processed.toLocaleString('ru-RU')+' / '+data.total.toLocaleString('ru-RU');if(logRows[logRows.length-1]!==name){logRows.push(name);addLog((kind==='clean'?'Очистка: ':'Проверка: ')+name);} }
    function finish(data,kind,ok=true){if(!active)begin(kind);const a=active;a.freed=Number(data.freed)||0;a.deleted=Number(data.deleted)||0;a.skipped=Number(data.skipped)||0;state.textContent=ok?(kind==='clean'?'Завершено':'Проверка завершена'):'Не выполнено';state.dataset.state=ok?'done':'error';title.textContent=ok?(kind==='clean'?'Очистка завершена':'Проверка завершена'):'Операция завершилась с ошибкой';detail.textContent=kind==='clean'?'Удалено '+a.deleted.toLocaleString('ru-RU')+' · пропущено '+a.skipped.toLocaleString('ru-RU'):'Найдено данных: '+(Number(data.totalSize)||0)+' Б';percent.textContent=ok?'100%':'—';bar.style.width=ok?'100%':'0%';count.textContent=kind==='clean'?'Удалено: '+a.deleted+' · пропущено: '+a.skipped:'Найдено: '+(Number(data.totalFiles)||0)+' файлов';freed.textContent='Освобождено: '+fmt(a.freed);addLog(ok?'Операция завершена':'Операция не выполнена',ok?'success':'error');if(kind==='clean'){const rows=readHistory();rows.unshift({label:a.kind==='clean'?'Очистка':'Быстрая очистка',date:new Date().toLocaleString('ru-RU'),freed:a.freed,deleted:a.deleted,skipped:a.skipped,ok});localStorage.setItem(HISTORY_KEY,JSON.stringify(rows.slice(0,30)));renderHistory();}active=null;}
    const originalAdd=window.chrome.webview.addEventListener.bind(window.chrome.webview);
    originalAdd('message',event=>{let d;try{d=typeof event.data==='string'?JSON.parse(event.data):event.data;}catch{return;}if(!d?.type)return;if(d.type==='scanStarted'||d.type==='quickScanStarted')begin('scan');if(d.type==='cleanStarted'||d.type==='quickCleanStarted')begin('clean');if(d.type==='scanProgress'||d.type==='quickScanProgress')progress(d,'scan');if(d.type==='cleanProgress'||d.type==='quickCleanProgress')progress(d,'clean');if(d.type==='scanResult'||d.type==='quickScanResult'){const total=(d.results||[]).reduce((s,r)=>s+(Number(r.size)||0),0),files=(d.results||[]).reduce((s,r)=>s+(Number(r.files)||0),0);finish({totalSize:total,totalFiles:files},'scan');}if(d.type==='cleanResult'||d.type==='quickCleanResult')finish(d,'clean');if(d.type==='error')finish({},active?.kind||'clean',false);});
    $('clearHistoryButton')?.addEventListener('click',()=>{localStorage.removeItem(HISTORY_KEY);renderHistory();});renderHistory();
})();
