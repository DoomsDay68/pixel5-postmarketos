# Встановлення

[English](INSTALL.md)

**Усе на телефоні буде стерто.** Команди нижче повторюють те, що ми робили на
своєму телефоні. Повне встановлення саме з цього репозиторію на чистий телефон
**ще не повторювали**, тому читайте кожен крок, перш ніж виконувати.

## Що потрібно

- Pixel 5 (**redfin**) з **розблокованим завантажувачем**. Розблокування теж стирає дані.
- Уже встановлена й робоча LineageOS 24.0. У нас була збірка від 30.11.2026 і її
  `dtbo` у слоті b. Перевірку AVB в обох слотах уже було вимкнено (`vbmeta`, прапорці 3).
  З іншим початковим станом не перевіряли.
- ПК із Linux, [pmbootstrap](https://wiki.postmarketos.org/wiki/Pmbootstrap) (у нас
  3.13.0), `fastboot`, `unzip`, `debugfs` (e2fsprogs) і близько 25 ГБ місця.
- Заводський образ **redfin-up1a.231105.001.b2** з
  <https://developers.google.com/android/images>. З нього беруться прошивки, і він же
  потрібен для повернення на Android. Збережіть його.

## 1. Збірка

```sh
pmbootstrap init          # канал edge, пристрій будь-який; завантажить pmaports
tools/prepare.sh "$(pmbootstrap config aports)" ~/Downloads/<заводський образ>.zip
pmbootstrap init          # vendor: google, device: redfin, UI: none,
                          # service manager: openrc,
                          # extra packages: redfin-gui,redfin-modem-tools
pmbootstrap install --no-split    # запитає пароль вашого користувача
pmbootstrap export
```

Ми використовували pmaports на коміті `eb459c510e1d8293970cd71813dafd51f86e7bfa`.
Оберіть надійний пароль: SSH увімкнено.

## 2. Прошивання

Від'єднайте всі інші телефони. Завантажувач: утримуйте **живлення + гучність вниз**.

```sh
fastboot devices                       # запишіть серійний номер
S=<серійний номер>
fastboot -s $S getvar product          # має бути: redfin
fastboot -s $S getvar unlocked         # має бути: yes
cd /tmp/postmarketOS-export
fastboot -s $S flash userdata google-redfin.img      # стирає ваші дані
fastboot -s $S flash boot_b boot.img
fastboot -s $S flash vendor_boot_b vendor_boot.img
fastboot -s $S set_active b
fastboot -s $S reboot
```

Повідомлення `Invalid sparse file format at header magic` на першому кроці нешкідливе.
Слот a не змінюється, але LineageOS у ньому може не запуститися без своїх даних.

## 3. Перший запуск

Певний час видно логотип Google, потім з'являється оболонка. Через кабель USB:

```sh
ssh <користувач>@172.16.42.1
nmtui                                  # під'єднатися до Wi-Fi
```

Якщо за дві хвилини нічого немає, переверніть штекер USB і пошукайте на ПК мережу
`172.16.42.x`. Для Docker скопіюйте `docker/` на телефон і запустіть там `setup.sh` від root.

| Налаштування | Де |
|---|---|
| Межі заряду | `/etc/conf.d/redfin-gauge` |
| Місце | `redfin-gps` |
| Рівень світла | `/run/redfin-light/level` |

## Оновлення ядра чи пакета пристрою

Встановлення пакета оновлює лише файли в `/boot`. Розділи завантаження теж треба
записати: зробіть export і прошийте `boot_b` та `vendor_boot_b`, як вище.
`userdata` повторно не прошивайте, якщо не хочете стерти систему.

## Повернення на Android

**Ми цього не випробовували.** Розпакуйте заводський образ, від'єднайте інші телефони,
відкрийте завантажувач і запустіть `flash-all.sh` від Google. Телефон буде стерто. Не
блокуйте завантажувач, доки Android не запуститься нормально.

## Чого не робити

- Не записуйте розділи `modemst1`, `modemst2`, `fsg`, `fsc`, `persist`: там IMEI та
  калібрування саме вашого телефона. Ніколи не публікуйте їхні копії.
