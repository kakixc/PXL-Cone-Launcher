# PXL Cone 0.1.0-alpha.2

A focused security and authentication update. The interface and existing features are unchanged.

## Changes

- Backported PineconeMC 11.1.1's CurseForge import protection: pack overrides cannot point outside the temporary import folder. Update before importing packs from untrusted sources.
- Backported PineconeMC 11.1.2's Ely.by client registration and PKCE fixes, plus the correct Ely.by dialog when signing in again.
- Added regression coverage for import path traversal and archive round-trip preservation.

## Updating

Close PXL Cone before updating. For Windows Setup, install over the existing installation. For Portable, extract the new archive into the existing launcher folder and replace application files; preserve `UserData`. Back up important worlds first. Executable replacement remains manual.

## Verification and limitations

- Windows Release build and 153 automated checks passed. Portable alpha.1 → alpha.2 replacement preserved all files in an isolated test profile.
- `.pxlconep` and `.pxlt` export/import retained hashes of five copied mod JARs, a test config and a copied world, plus memory settings and component metadata. This checks archive preservation, not gameplay compatibility of those files.
- A fresh interactive Ely.by sign-in was **not tested**. Existing stored sessions are not treated as proof of this fix.
- Inno Setup update-over-alpha.1 was **not tested** in this pass; its safety preflight could not establish that it would avoid an existing installation.
- Linux AppImage is experimental and has **not been manually tested on a desktop Linux system**. Minecraft launch and desktop integration are not confirmed.
- Other [alpha limitations](ALPHA_0.1.0_NOTES.md#known-limitations) still apply.

## Русский

Точечное обновление безопасности и авторизации, без изменений интерфейса.

- Перенесена защита PineconeMC 11.1.1: путь overrides в архиве CurseForge не может выходить за временную папку импорта. Обновитесь перед импортом сборок из непроверенных источников.
- Перенесены исправления PineconeMC 11.1.2 для Ely.by: регистрация клиента, PKCE и правильное окно повторного входа.
- Добавлены проверки обхода пути и сохранности содержимого архивов.

Перед обновлением закройте лаунчер и сохраните резервные копии важных миров. Windows Setup устанавливается поверх прежней версии; Portable распаковывается с заменой файлов приложения и сохранением `UserData`.

Windows собрана; 153 автоматические проверки прошли. Проверены обновление Portable и сохранность модов, настроек и копии мира при экспорте/импорте. **Свежий вход Ely.by и обновление через Inno в этой проверке не выполнены. Linux AppImage экспериментальный, ручная проверка на настольном Linux не выполнена.** Проверка архивов не означает проверку совместимости содержимого в игре.
