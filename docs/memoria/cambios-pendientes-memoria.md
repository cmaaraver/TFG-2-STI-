# Cambios pendientes de meter en la memoria (Word)

La memoria en Word (`Memoria_TFG_Calidad_Agua_LoRaWAN.docx`) se regeneró el **25-11-2026** (PR 27 y PR 28) con
todos los cambios de los PR 21 a 26: protoboard en la caja estanca (plano 3B), pines S_VP/S_VN, SEN0262, placa del
SEN0204, firmware real, comandos del modo calibración, checklist visual con los dibujos `calib-*.png` y hoja de
resultados en el apartado 5.6. **No queda nada pendiente de los PR hasta el 26.**

Si cambia algo más, se apunta aquí en una tabla (fecha, PR, qué cambió, dónde va en la memoria) hasta la próxima
regeneración.

| Fecha | PR | Qué cambió | Dónde va en la memoria |
|---|---|---|---|
| 2026-12-09 | 29 | Llega el módulo RS485: **HW-97** (MAX485). Va a 3,3 V (pull-up de 10k a VCC), DE+RE unidos a GPIO25, A/B en las bornas verdes. Comandos nuevos `o2` y `buscar` en el modo calibración | **Hecho el 14-12-2026 (PR 30)**: Word regenerado (60 págs) con el HW-97 en material, conexionado, comandos y presupuesto (1,52 €, total 888,00 €) |

## Datos que saldrán de la calibración (para los [COMPLETAR] del Word)

- mV del pH en los tampones 7 y 4 y lecturas de comprobación (fase 2, criterio ±0,1 pH).
- Cero del nivel y tabla de 5 en 5 L; `alturaLlenoMm` real del bidón.
- Litros a los que el SEN0204 cambia a "hay agua".
- Con el RS485: salinidad de fábrica del SEN0681, temperatura frente al termómetro y O2 tras calibrar.
