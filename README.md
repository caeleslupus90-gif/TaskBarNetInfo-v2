# TaskbarNetInfo

Компактное Windows-приложение для отображения сетевой информации
непосредственно в панели задач Windows.

## Технологии

- C++17
- Win32 API
- MSVC
- Windows SDK
- Visual Studio 2026

## Архитектура

- Application — жизненный цикл приложения и обработка сообщений Windows.
- NetworkMonitor — мониторинг сетевой активности.
- IPAddressMonitor — получение LAN и WAN IP.
- TaskbarDisplay — отображение информации в панели задач.
- Settings — настройки приложения.

Модули добавляются по мере реализации соответствующей функциональности.

## Сборка

Откройте TaskbarNetInfo.sln в Visual Studio.

Выберите:
- Configuration: Debug или Release
- Platform: x64

Выполните Build Solution.

## Принципы разработки

- Только необходимые компоненты.
- Чистый Win32 API.
- Минимум сторонних зависимостей.
- Отсутствие системы плагинов и скинов.
- Самостоятельная архитектура, без переноса TrafficMonitor.