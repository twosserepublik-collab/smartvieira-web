# Guía Paso a Paso de Pedido en JLCPCB — SmartVieira PCB v12.0 ("100% Cero Soldaduras")

## 1. Archivos listos para subir a `jlcpcb.com`
1. **Gerbers + Taladros (`.zip`):** `Gerbers_JLCPCB_SmartVieira_v12.zip`
2. **Lista de materiales (`BOM`, 19 referencias únicas / 29 componentes montados):** `BOM_JLCPCB_SmartVieira_v12.csv`
3. **Posicionamiento (`CPL / Pick & Place`):** `CPL_PickAndPlace_JLCPCB_SmartVieira_v12.csv`

> **Nota sobre librerías de encapsulados:** Los encapsulados, coordenadas de pines y rotaciones `0°` se han verificado 1 a 1 frente a la librería oficial de **JLCEDA / EasyEDA Official Library** (https://lceda.cn/ · https://easyeda.com).

---

## 2. Qué viene YA SOLDADO de fábrica en cada placa ("Cero Soldaduras")
- **`U1` (`WCH CH592F`, `LCSC C39831287`):** Microcontrolador BLE 5.3 RISC-V + DC-DC integrado (`0,7 µA` sleep, hasta `4–5 años` con 2×AAA).
- **`U2` (`Diodes Inc. PAM8904EGPR`, `LCSC C510550`):** Driver piezoeléctrico charge-pump `3×` diferencial de **`18 Vpp`** (`EN1=PB14`, `EN2=PA9`, `DIN=PA12/PWM4`).
- **`BZ1` (`XHXDZ SMD9018` compatible `Murata PKMCS0909E4000-R1`, `LCSC C49246958`):** Zumbador piezoeléctrico pasivo SMD `9 × 9 × 1,8 mm` (`4 kHz`, hasta `25 Vpp`) **ya soldado por robot en la cara superior**, con `+6,41 mm` de cámara acústica libre bajo la cúpula de la concha. *(Además se mantienen en la cara inferior los 2 pads `PZ1` y `PZ2` por si en el lote prototipo quieres comparar también un disco cerámico pegado al diafragma ciego de `0,80 mm`).*
- **`BT1` (`MYOUNG MY-AAA-12-J`, `LCSC C5371799`, negativo `-` con muelle cónico) y `BT2` (`MYOUNG MY-AAA-13-J`, `LCSC C5371801`, positivo `+` con tetón `Ø 4,5 mm` sin muelle):** Pareja oficial emparejada de MYOUNG para `2×AAA` en serie (planos `WD-CP-0238` y `WD-CP-0239`), ambas con la misma huella THT de 2 pines a `6,10 mm` en `(±6,55, +8,85 mm)` y `Rotation = 270°` (`+Y`), soldadas de fábrica por JLCPCB.
- **`ANT1` (`Walsin RFANT3216120A5T`, `LCSC C127629`) + `Y1` (`YXC 32MHz ±10ppm`, `LCSC C2982343`):** Antena cerámica BLE 2.4 GHz con zona *RF Keep-Out* libre de cobre y cristal de precisión.
- **`LED1..LED6` (`LCSC C2286 / C965804 / C965807`) + `Q1` (`AO3401A` protección inversión polaridad) + `D1` (`B5819W` alimentación pogo USB 5V) + pasivos Basic (`$0` setup fee).**

---

## 3. Opciones exactas a marcar en `jlcpcb.com`
- **Base Material:** `FR-4` · **Layers:** `2` · **PCB Thickness:** **`1.6 mm`** *(calibrado al milímetro con el cajón anti-empuje y la horquilla del tornillo frontal `S_Front` de `Base_v12`)*
- **PCB Color (Solder Mask):** **`White` (Blanco, `+0 €`)** *(refleja hasta un 85 % más la luz de los 6 LEDs RGB hacia las ondas translúcidas de la concha)*
- **Surface Finish:** `HASL (with lead)` o `LeadFree HASL` *(o `ENIG` si prefieres acabado oro en los 5 pads pogo-pin `TP1..TP5`)*
- **PCB Assembly (PCBA):** Activar **`PCB Assembly`**
  - **PCBA Type:** `Economic` · **Assembly Side:** `Top Side`
  - **PCBA Qty:** `10` (prototipo inicial) o `100` / `500`
  - **Confirm Parts Placement:** `Yes` *(revisa en el visor 3D de JLCPCB que todos los componentes encajan sobre sus huellas; si algún carrete muestra rotación distinta, pulsa `Rotate` en su visor 3D antes de confirmar)*.
- **Envío a España:** **`EuroPacket`** (DDP con IVA IOSS prepagado en pedidos `< 150 €`, sin recargos de despacho aduanero).

---

## 4. Piezas mecánicas sueltas para cerrar la carcasa (sin soldar nada)
1. **Puente serie pasivo trasero de las 2×AAA:** `1 × MYOUNG MY-AAA-14-J` (**`LCSC C5371800`**, plano `WD-CP-0240`: mitad izquierda con tetón `+` sin muelle para la Pila 1 y mitad derecha con muelle cónico `-` para la Pila 2; se desliza a mano sin soldar en la ranura trasera anti-holgura de `Base_v12` en `Y = 132,27..133,72 mm`, `Z = 27,00 mm`, aplicando `3,38 mm` de precarga de muelle exacta a cada pila para `0,0 mm` de baile).
2. **Tornillería inoxidable estanca:** `5 × Tornillos autorroscantes para plástico M2 × 8 mm` en acero inoxidable `A2/A4` + `5 × micro-arandelas tóricas de silicona M2` (quedan `0,40 mm` embutidos bajo rasante) + cordón tórico de silicona `Ø 1,2 mm` en el canal perimetral 360°.
