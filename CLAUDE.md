# CLAUDE.md — TFG Monitorización de calidad del agua (LoRaWAN)

Este fichero lo lee Claude Code al abrir el repositorio. Es el plan maestro del proyecto.
Léelo entero antes de hacer nada y consulta la carpeta `docs/` para los detalles.

## 1. Contexto

- TFG de 2º de Grado Superior STI (Sistemas de Telecomunicaciones e Informáticos), CPIFP Los Viveros (Sevilla).
- Equipo: Carlos Maraver Román (responsable técnico) y Rubén Trillo García.
- Objetivo: maqueta exterior (depósito + bomba de recirculación + sensores) alimentada con energía solar,
  que mide la calidad del agua (oxígeno disuelto, pH, temperatura y nivel; **sin caudal**, decisión de 2026-11-17),
  envía la telemetría por LoRaWAN al gateway situado en el edificio, la guarda con fecha y hora en
  una base de datos y la muestra en un panel accesible desde fuera del instituto.
- Referencia: cartel del centro **"Proyecto de innovación colaborativo en digitalización aplicada"**
  (`docs/img/cartel-referencia.jpg`): depósito con sensores de nivel ultrasónico, temperatura, presión, pH y flujo,
  sistema de adquisición y control, pantalla local opcional, Internet, app móvil, plataforma web y servidor con BD.
  Nuestra versión sustituye WiFi por LoRaWAN privado, añade oxígeno y **no tiene sensor de presión ni de flujo**;
  la "app" es la web adaptada al móvil. Comparación bloque por bloque en `docs/11-cartel-referencia.md`
  (2026-11-19): las diferencias se explican, no se esconden. **No se mide conductividad** (decisión de 2026-09-29).
- Las sondas van **colgadas directamente dentro del depósito** (no hay cámara de medida aparte);
  el depósito es un bidón de 25 L y **no hay caudalímetro** (2026-11-17: no lo tenemos).
- **La bomba va aparte** (decisión de 2026-10-26): tiene su propia alimentación y no se conecta al nodo
  (sin MOSFET, GPIO 12 libre). Va fuera del bidón y mueve el agua con dos mangueras (aspiración y retorno);
  el nodo no la vigila (sin caudalímetro).
- El nodo y los sensores de la maqueta son **autónomos**: panel solar + batería LiFePO4,
  sin cables de 230 V ni de red.

## 2. Arquitectura (resumen)

```
 [Sondas] → [LILYGO ESP32 LoRa] ~~~ LoRaWAN EU868 ~~~ [MikroTik wAP LR8] 172.16.50.2 (fija)
                 (nodo solar)                               │ PoE (inyector)
                                                            ▼
                              switch del instituto, VLAN 500 (172.16.50.0/24, sin etiquetar)
                                     │                                   │
                  ┌─────────────────┐│                                   │ puerta de enlace 172.16.50.1
                  │ Raspberry Pi 5  ├┘ eth0 172.16.50.3 (fija)           ▼ (router del instituto) → Internet
                  └─────────────────┘ todo el servidor en Docker    https://rpi-lora.<red>.ts.net (web pública, Funnel)
```

Red (decisión de 2026-10-23): VLAN 500 del instituto, puerta de enlace 172.16.50.1, wAP en 172.16.50.2 y
Raspberry en 172.16.50.3, las dos con IP fija. Sin red privada, sin NAT en la Raspberry y sin adaptador USB.
Los datos de red están solo en `raspberry/red/red.env`.

| Equipo | Función | Software |
|---|---|---|
| LILYGO (nodo, maqueta exterior) | Mide los sensores (la bomba va aparte y no se vigila), envía cada 15 min, duerme | Firmware PlatformIO + RadioLib (LoRaWAN 1.1, OTAA) |
| DFR1120-868 (maqueta, fase 7) | Relé controlado por downlink (llenado o alarma) | Configuración propia de DFRobot |
| wAP LR8 | Gateway LoRaWAN, reenvía por UDP 1700 | RouterOS (packet forwarder nativo) |
| Raspberry Pi 5 | **Todo el servidor**: firewall, NTP para el wAP, servidor LoRaWAN, MQTT, base de datos, web pública con Tailscale Funnel | Raspberry Pi OS Lite 64 bits, NetworkManager, chrony, ufw, Tailscale, Docker (`raspberry/docker-compose.yml`): ChirpStack v4 + Gateway Bridge + Redis + Mosquitto + TimescaleDB + ingestor + web + Caddy |

Ya **no hay PC de datos ni Grafana** (decisión de 2026-09-29): la base de datos y una web propia
van en la Raspberry.

Flujo de datos: nodo → wAP → ChirpStack (decodifica con `raspberry/codec/decoder.js`) → MQTT (QoS 1)
→ ingestor → TimescaleDB → web (tiempo real por NOTIFY + SSE, gráficas del histórico con ECharts)
→ Caddy (:80) → Tailscale Funnel (HTTPS) → `https://rpi-lora.<red>.ts.net`.
El instituto no puede abrir puertos (decisión de 2026-10-26): **no se usa DuckDNS**.

Detalle completo en `docs/02-arquitectura-red.md`.

## 3. Reglas para Claude Code

1. **Idioma**: código comentado en español, nombres de variables en español sencillo. Documentación en español.
2. **No inventar datos de hardware.** Registros Modbus del SEN0681, pines de la LILYGO, fórmulas de sondas,
   parámetros de ChirpStack o RouterOS: si no están confirmados en este repo, se consultan en la
   documentación oficial (wiki DFRobot, pinout LILYGO, docs ChirpStack/MikroTik) y se cita la fuente
   en un comentario. Si no se puede confirmar, se deja un `TODO VERIFICAR` y se avisa.
3. **Secretos fuera de git**: claves LoRaWAN, contraseñas de la BD y de ChirpStack en `secrets.h` / `raspberry/.env`
   (existen plantillas `*.example`). Añadir al `.gitignore`.
4. **Hora siempre en UTC** en la base de datos (`timestamptz`). La web muestra Europe/Madrid.
5. **Todo en Docker Compose** (`raspberry/docker-compose.yml`) con `restart: unless-stopped`, volúmenes con nombre y healthchecks.
6. **Cambios pequeños y probados**: después de cada tarea, explicar cómo probarla y qué salida se espera.
7. **Documentación**: cada fase deja escrito en `docs/` qué se hizo, comandos usados, capturas pendientes
   y problemas encontrados, en tono natural de alumno de grado superior (claro, sin florituras).
   No mencionar el trabajo externo de ningún miembro del equipo.
8. Antes de tocar la red de la Raspberry por SSH, dejar siempre una vía de acceso alternativa
   (teclado/monitor o el otro interfaz) para no quedarse fuera.

## 4. Estructura del repositorio

```
README.md                     ← portada del repositorio con el índice de todo
CLAUDE.md                     ← este plan
docs/
  01-lista-material.md        ← material disponible y lista de compra
  02-arquitectura-red.md      ← VLAN 500 e IPs, NTP, acceso remoto, seguridad
  03-conexionado-nodo.md      ← cómo cablear y montar la LILYGO y los sensores
  04-formato-payload.md       ← formato binario del mensaje LoRaWAN (v2; caudal y conductividad siempre "sin dato")
  05-indice-memoria.md        ← índice provisional de la memoria
  06-maqueta.md               ← maqueta exterior, ciclo de bombeo y balance de energía
  07-lista-compra.md          ← lo que hay que comprar, con enlaces y precios
  07-lista-compra.xlsx        ← la misma lista en hoja de cálculo, para el centro
  08-guia-instalacion.md      ← guía de instalación completa, de la caja de material a la web funcionando
  09-acceso-internet.md       ← web pública con Tailscale Funnel y qué pedir al coordinador TIC
  10-prompts-claude-code.md   ← prompts para Claude Code: Raspberry por SSH y LILYGO por USB
  11-cartel-referencia.md     ← cartel de referencia del centro comparado bloque por bloque con nuestro sistema
  12-guia-montaje.md          ← montaje cable a cable en la protoboard de la caja (colores, columnas, pines) y pasos; PDF al lado
  13-guia-calibracion.md      ← grabar el firmware real (lilygo_t3_simple) y calibrar pH, nivel, SEN0204 y SEN0681 paso a paso
  14-checklist-calibracion.md ← checklist visual del taller (persona hace lo físico, Claude manda comandos); PDF al lado, dibujos img/calib-*
  img/                        ← esquemas (.png y .svg editables), pantalla OLED y capturas de la web (datos simulados)
  memoria/                    ← memoria del TFG en Word (.docx), planos, capturas de la web y fuentes-word/ (scripts que generan el Word);
                                cambios-pendientes-memoria.md = lo cambiado desde el último Word, para el documento final
firmware/nodo-agua/           ← proyecto PlatformIO de la LILYGO (OLED con logo de Los Viveros y temporizador del envío)
  herramientas/logo_a_xbm.py  ← convierte el logo PNG en include/logo.h
  herramientas/calibrar.py    ← manda comandos al modo calibración por el puerto serie (para scripts o Claude Code)
pruebas/                      ← pruebas sin hardware (README.md); payload/: payload.h → decoder.js → ingestor;
                                servidor/: wAP y nodo simulados (join OTAA 1.1 + uplink) contra el servidor
raspberry/                    ← todo el servidor (ver raspberry/README.md para ponerlo en marcha)
  instalar.sh                 ← instalación completa de la Raspberry con un solo script
  docker-compose.yml          ← ChirpStack, Mosquitto, TimescaleDB, ingestor, web, Caddy
  .env.example                ← plantilla de contraseñas (.env no se sube)
  configuracion/              ← ChirpStack (eu868, MQTT QoS 1) y Gateway Bridge
  codec/decoder.js            ← decodificador del payload para ChirpStack v4
  mosquitto/mosquitto.conf    ← broker interno con cola persistente
  db/                         ← creación de las bases de datos, tablas y usuarios
  ingestor/                   ← MQTT → TimescaleDB
  provisionar/                ← alta automática en ChirpStack (gateway, perfil con decoder.js, nodo) y secrets.h
  web/                        ← API (FastAPI) + página en tiempo real con gráficas (ECharts)
  caddy/                      ← proxy de la web en el puerto 80 (el HTTPS lo pone Tailscale Funnel)
  red/                        ← red.env (IPs de la VLAN 500), NetworkManager, chrony y firewall
  backup.sh                   ← copia diaria de las dos bases de datos
```

## 5. Datos pendientes (preguntar antes de cerrar la tarea afectada)

- [x] Modelo de la LILYGO: **T3 V1.6.1** con SX1276 (serigrafía `T3_V1.6.1 20210104`, 2026-10-26). Es el entorno `lilygo_t3_v1_6_1`.
- [x] Material: ya está todo, no hay que comprar nada (2026-10-26). Presencia de agua SEN0204 (SEN0509 de repuesto); KIT0139 de 0-5 m.
- [x] Ubicación: maqueta FUERA del edificio con alimentación solar; gateway en el mástil de la azotea del instituto (decisión de 2026-10-26, `docs/02`).
- [x] Agua de red (dulce): salinidad del SEN0681 a 0 ‰ (es un ajuste del sensor de oxígeno, no un sensor).
- [x] Sin sonda de conductividad; sondas dentro del depósito, sin cámara de medida.
- [x] Conductividad quitada del firmware (`config.h`, `sensores.cpp`). El formato del payload **no cambia**:
      los bytes 8-9 van siempre a 0xFFFF ("sin dato"), `decoder.js` da `null` y la BD guarda NULL (`docs/04`).
      Si algún día se quiere quitar también de `decoder.js`/`10-init.sql`/ingestor, sería payload v3: preguntar antes.
- [x] Bomba aparte, con su propia alimentación y sin conexión al nodo (2026-10-26).
- [x] Depósito = bidón de plástico de 25 L (2026-11-17, `docs/06` apartados 1.1-1.4). Agujeros solo arriba; nivel en % en la web.
- [ ] Medidas reales del bidón (alto, boca) y diámetros del SEN0681, KIT0139 y bomba; calibrar el nivel de 5 en 5 L
      (comando `nivel0` del modo calibración y `BIDON` en `raspberry/web/static/app.js`; `docs/13-guia-calibracion.md`).
- [x] Montaje real (2026-11-13): todo se lee con la LILYGO, sin ADS1115 ni aislador (entorno `lilygo_t3_simple`,
      `docs/03` apartado 0, `docs/img/conexionado-simple.png`). LILYGO por USB con respaldo; sensores con fuente de 12 V de PC.
- [x] Módulo RS485: **HW-97** (MAX485, DI/DE/RE/RO y VCC/B/A/GND), llegó el 2026-12-09. Alimentado a 3V3 (sus pull-up
      de 10k van a VCC), DE+RE unidos a GPIO25 (`docs/12` paso 5). Falta probarlo con el SEN0681 (`o2`, `buscar`, `sal0`).
- [x] Sin caudalímetro (2026-11-17): `HAY_CAUDALIMETRO 0` en `config.h`, el caudal va como "sin dato" (0xFFFF) y la web
      no lo enseña. El payload no cambia. Idea pendiente de que Carlos la quiera: SEN0509 (tubo de 6 mm) en el retorno
      como "bomba en marcha sí/no" con el bit "bomba sin caudal".
- [ ] Consumo real del DFR1120 en reposo (si es clase C escucha siempre y gasta más).
- [x] Registros Modbus del SEN0681 puestos en `config.h` (wiki del SEN0680: dirección 1, 4800 baudios, O2 en 0x0002, T en 0x0004).
      Falta comprobarlos con el sensor real y ver la salinidad de fábrica.
- [x] Permiso del coordinador TIC del centro para conectar la Raspberry y el wAP a la VLAN 500 y usar Tailscale
      (2026-10-29: "ya está"; el DNS se queda en 1.1.1.1 y 192.168.2.1).
- [x] Red: VLAN 500, puerta de enlace 172.16.50.1, wAP 172.16.50.2 y Raspberry 172.16.50.3 con IP fija (2026-10-23).
- [x] Confirmado con el TIC (2026-10-29): .2 y .3 fuera del DHCP y el DNS se deja en 1.1.1.1 y 192.168.2.1
      (172.16.50.1 no hace de DNS). Si cambia algo, se toca solo `raspberry/red/red.env`.
- [x] El centro no puede abrir puertos (2026-10-26): web pública con Tailscale Funnel, sin DuckDNS (`docs/09`).

## 6. Fases, tareas y criterios de aceptación

### Fase 1 — Organización
- [x] Material conseguido (`docs/01-lista-material.md`); ya no hay que comprar nada.
- [ ] Cronograma y reparto de tareas en `docs/memoria/planificacion.md`.
- **Hecho cuando**: el tutor ha validado la lista y el plan.

### Fase 2 — Banco de pruebas del nodo (en el aula, con alimentación USB)
- [x] Placa confirmada: T3 V1.6.1 (pines de `config.h`).
- [x] Compilar el firmware (`pio run`) sin errores (sin hardware, 2026-10-26).
- [ ] Leer ADS1115 (pH, nivel, batería) por el monitor serie en modo calibración.
- [ ] Leer SEN0681 por RS485 (oxígeno + temperatura) y poner salinidad a 0 si el agua es dulce.
- [ ] Calibrar pH (tampones 7 y 4) y guardar en NVS.
- **Hecho cuando**: el monitor serie muestra valores coherentes con las soluciones patrón (±0,1 pH).

### Fase 3 — Red y servidor en la Raspberry Pi 5 (`raspberry/README.md`)
- [x] Raspberry Pi OS Lite 64 bits (Debian 13 trixie) en la microSD, usuario `charlie`, actualizada (2026-10-29).
      Mirror de Debian cambiado a `ftp.de.debian.org` porque la red del centro corta `deb.debian.org`.
- [x] Red con `raspberry/red/configurar-red.sh`: eth0 = 172.16.50.3/24 fija en la VLAN 500, puerta de enlace
      172.16.50.1, DNS 1.1.1.1 y 192.168.2.1 (`raspberry/red/red.env`, `docs/02`) (2026-10-29).
- [ ] chrony como servidor NTP para el wAP (172.16.50.2) ✔ y `timedatectl` sincronizado ✔; falta batería RTC.
- [x] `.env` generado y `docker compose up -d --build`: ChirpStack v4 (eu868, MQTT **QoS 1**),
      Gateway Bridge (UDP 1700), Mosquitto interno, TimescaleDB, ingestor, web y Caddy (2026-10-29).
- [x] wAP LR8: IP estática 172.16.50.2/24 en bridgeLocal, puerta de enlace 172.16.50.1, NTP → 172.16.50.3, servidor LoRa → 172.16.50.3:1700
      (2026-11-12, `raspberry/red/wap-lr8.rsc`; gateway-id 04F41CFFFFC15CEB).
- [ ] Alta en ChirpStack: gateway (EUI del wAP), perfil de dispositivo EU868 / LoRaWAN 1.1 / OTAA / clase A,
      codec `decoder.js`, dispositivo con DevEUI y claves. Lo hace solo el contenedor `provisionar` (lo lanza
      `instalar.sh`) y deja `secrets.h` escrito. Hecho todo menos el gateway (falta el EUI del wAP, 2026-10-29).
- [x] Firewall con `raspberry/red/firewall.sh` (2026-10-29).
- **Hecho cuando**: el nodo hace join, los uplinks salen decodificados en ChirpStack y aparecen en la web al momento.

### Fase 4 — Base de datos y web
- [x] Comprobar cola persistente: parar el ingestor, enviar 2 uplinks, arrancarlo → deben entrar en la BD
      (2026-10-29 con uplinks simulados por MQTT; repetir con el nodo real).
- [ ] Web: tarjetas en tiempo real, gráficas del histórico (1 h, 5 h, 24 h, 1 semana, 30 días, personalizado), descarga CSV.
- [ ] Ajustar los rangos de color de las tarjetas (`raspberry/web/static/app.js`) con datos reales.
- [x] Copia de seguridad diaria (`raspberry/backup.sh` en cron) y prueba de restauración (2026-10-29).
- **Hecho cuando**: hay 24 h de datos en la BD con hora correcta y se ven en la web.

### Fase 5 — Acceso remoto
- [x] Tailscale: cuenta del equipo, Raspberry dada de alta y *key expiry* desactivado para `rpi-lora` (2026-10-29).
- [x] Coordinador TIC: 172.16.50.2 y .3 fuera del DHCP de la VLAN 500 y permiso para Tailscale (sin abrir puertos) (2026-10-29).
- [x] Web pública con `tailscale funnel`: `https://rpi-lora.tailc40e5c.ts.net` (2026-10-29).
- [ ] Tailscale en la Raspberry ✔ y en los equipos del grupo; ChirpStack solo por `tailscale serve` ✔ (puerto 8443).
- **Hecho cuando**: se ve la web desde un móvil con datos móviles, fuera del instituto.

### Fase 6 — Maqueta, energía e instalación exterior
- [ ] Montar la maqueta: bidón de 25 L con los agujeros de `docs/06`, bomba fuera con sus dos mangueras y sondas colgadas del tapón (`docs/06-maqueta.md`).
- [ ] Medir consumo real (nodo activo, deep sleep, DFR1120) y revisar el balance de `docs/06-maqueta.md`.
- [ ] Montaje en caja estanca según `docs/03-conexionado-nodo.md`.
- [ ] Montar el gateway en el mástil de la azotea (`docs/02-arquitectura-red.md`, apartado del mástil) y medir RSSI/SNR.
- [ ] Pruebas de campo: RSSI/SNR, autonomía, estabilidad de lecturas durante 1 semana.
- **Hecho cuando**: una semana sin pérdidas significativas de paquetes y batería estable.

### Fase 7 — Alarmas y actuador (ampliación)
- [ ] Node-RED (contenedor en el mismo compose): alarmas por umbral (pH, O2, nivel, batería, nodo sin transmitir > 1 h).
- [ ] DFR1120-868 dado de alta como segundo nodo; downlink para activar su relé (baliza) ante alarma.
- [ ] Downlink de configuración al nodo principal: cambiar intervalo de envío (fPort 10).

### Fase 8 — Documentación (se hace en paralelo desde la fase 1)
- [ ] Capítulos de la memoria en `docs/memoria/`.
- [ ] Anexos: esquemas, código, configuración, pruebas y resultados.
