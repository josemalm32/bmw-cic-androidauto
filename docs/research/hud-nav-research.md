# Guiado AA en HUD / KOMBI con CIC — investigación (2026-12-02)

Solo investigación. Sin cambios de código. Leyenda: **[V]** verificado (offset/URL), **[M]** de memoria / no verificado en esta sesión, **[S]** suposición.

## Resumen
- El CIC **no** manda "flecha + distancia" como datos simples al KOMBI/HUD. El proceso de navegación (`CicHighEceUsaSecond`, componente `HUDControlImpl`) **dibuja** el guiado en un **terminal gráfico remoto** (FBlock MOST `HUD_Terminal`, alojado en KOMBI/HUD): crea instancias (TopFrame, GuideIcon, Distance, Unit, ComingStreet, Bargraph, LaneGuidance, JunctionView), añade polígonos vectoriales (MOVE_TO/LINE_TO/curvas/arcos) y texto. **[V]**
- HmiMain solo tiene proxies de *ajustes* del HUD (`CPxyHUD_Terminal::CAdjustHUD`, `CHUDSelection`; `CPxyHUDInterface` Status/Control). Las funciones de dibujo (CreateInstance, TextareaSetText, ImageAddPolygon/Bitmap…) solo aparecen en el proceso de nav. **[V]**
- Ruta recomendada: el plugin implementa un **cliente propio del FBlock HUD_Terminal** por MOST (el mismo mecanismo que usa `HUDControlImpl`) cuando la ruta nativa está inactiva, alimentado por el servicio *Navigation Status* de AA (enum de maniobra + distancia, no imagen). Antes hacen falta capturas MOST.

## 1. Lado AA — servicio Navigation Status
Fuente: protos de aasdk/openauto (github.com/f1xpl/aasdk, `aasdk_proto/`; forks de OpenDsh). Campos **[M]**: verificar contra el .proto antes de implementar.

Service discovery (`navigation_status_service` / `NavigationStatusService`):
- `minimum_interval_ms` (uint32, p. ej. 500–1000)
- `type`: `IMAGE` (1) o `ENUM` (2). Con ENUM el teléfono manda el tipo de maniobra; con IMAGE manda un PNG.
- `image_options { width, height, colour_depth_bits }` (solo IMAGE; típicamente 256x256).

Mensajes del canal (ids [M]):

| id | mensaje | contenido |
|---|---|---|
| 0x8001/0x8002 | InstrumentClusterStart/Stop (HU→teléfono) | pide/para el envío |
| 0x8003 | NavigationStatus | `status`: UNAVAILABLE/ACTIVE/INACTIVE/REROUTING |
| 0x8004 | NavigationNextTurnEvent | `road` (calle), `turn_side` LEFT/RIGHT/UNSPECIFIED, `event` (UNKNOWN, DEPART, NAME_CHANGE, SLIGHT_TURN, TURN, SHARP_TURN, U_TURN, ON_RAMP, OFF_RAMP, FORK, MERGE, ROUNDABOUT_ENTER, ROUNDABOUT_EXIT, ROUNDABOUT_ENTER_AND_EXIT, STRAIGHT, FERRY_BOAT, FERRY_TRAIN, DESTINATION), `image` (PNG si IMAGE), `turn_number` (salida de rotonda), `turn_angle` |
| 0x8005 | NavigationNextTurnDistanceEvent | `distance_meters`, `time_to_turn_seconds`, `display_distance_e3`, `display_distance_unit` (METERS/KM/MILES/FEET/YARDS…) |
| 0x8006/0x8007 | NavigationState / CurrentPosition (AA reciente: pasos, carriles) | opcional [M] |

El teléfono solo envía si el HU anuncia el servicio y (según la versión) tras InstrumentClusterStart. **[M]**

`cic-aa-plugin/src/libcicaa/aa_core.c` (origin/main 97071c2): la respuesta de service discovery (`aa_core.c:213`–`368`) anuncia input/sensor/video/media/speech/system/mic, **no** navegación. Haría falta: (a) añadir un servicio con canal nuevo y `navigation_status_service{minimum_interval_ms, type=ENUM}`; (b) aceptar CHANNEL_OPEN en ese canal (ya hay manejo genérico en `aa_core.c:511`); (c) enviar InstrumentClusterStart; (d) parsear 0x8003/4/5 a `{status, event, side, roundabout_exit, road[], dist_m, unit}`. **[S]** ENUM es mejor que IMAGE porque HUD_Terminal pinta vectores (aunque existe `ImageAddBitmap`).

## 2. Lado CIC (firmware HIGH_ECE_USA, `01_extracted/HIGH_ECE_USA/usr/`)
Proceso publicador: `HBproject/CicHighEceUsaSecond` (nav). Hilos `HUDControlThread` @0x1817c40 y `FBlockNavigationInfo` @0x1817bcc. **[V]**

HUDControl (todo en CicHighEceUsaSecond) **[V]**:
- Versión: `HUDControl Rev %s` @0x1a993bc; "3.4.2"/"20102024" @0x1a9744c.
- Renderers: `CPRgsHUDRenderer` (símbolo de guiado RGS), `CPHUDJVRenderer` (junction view), `CPHUDIZRenderer` (intersection zoom), `CPLrHUDRenderer` (carriles), 0x1a95ce8…0x1a9e314.
- Primitivas vectoriales: `MOVE_TO/LINE_TO/QUADRATIC_CURVE_TO/CUBIC_CURVE_TO` @0x1a969a4; `CPRgsHUDRenderer::drawCircularArc(...)` @0x1a96e84.
- Instancias que crea en el terminal: TopFrame, GuideIcon, 1./2.GuidingIcon, 1./2.DecreasingArrow, 1./2.LaneGuidance, ComingStreet, Distance, Unit, TopFrame2/3, Distance2/3, Unit2/3, JunctionView, Bargraph(3), Potentiometer, 0x1a97048–0x1a97198.
- Funciones del FBlock HUD_Terminal usadas: CreateInstance, SetVisibility, SwitchVisibility, TextareaSetText, ImageAddPolygon, ImageAddBitmap, ImageGetSize, ImageRemoveAllItems, PotentiometerSetValue, FrameAddItem, HUDSelection (status). Contadores @0x1a9727c, callbacks `on…RESULTACK` @0x1a99ba0–0x1a99e90, sesiones `TOPFRAME_SESSION_ID`/2/3 @0x1a971a4.
- Distancia: `sending to MOST: dist=%s unit=%s` @0x1a97f54; calle: `setTurnToStreet` @0x1a97d04.
- Destino KOMBI vs HUD: `onKombi_DisplaySelectionUpdate … res: %d/%d (x/y)` @0x1a98040; roles "HUDL7_rgs", "L6 Kombi HUD", "Rueko mit HUD" @0x1a96a08.
- Coding: `fGUIDING_KOMBI_HUD` @0x1a96a28, `fCOMINGSTREET_KOMBI_HUD` @0x1a96b00, `fJUNCTION_VIEW_HUD` @0x1a96bc8; en HmiMain `GUIDING_KOMBI_HUD` @0x103e088, `COMINGSTREET_KOMBI_HUD` @0x103d8ec. "E70-HUD problem 1" @0x1a9773c.
- Datos internos: SNC route guidance (`UPD_ID_RG_DistanceToNextManeuver` @0x19646ec, `UPD_ID_RG_NextManeuverDescriptorEx` @0x1964710; `CRGManeuver::getManInfoKombiAndAction` @0x1dd34f8).

Otro FBlock, `NavigationInfo` (servidor `CPDeviceNavigationInfoImpl` en Second, @0x1b86c2c…): publica estado RG, calle actual, distancia/tiempo/dirección al destino y posición, **no** la maniobra. HmiMain tiene el proxy `CPxyNavigationInfo` (StatusGuidance, NextDestination…). **[V]**

Root (`CicHighEceUsaRoot`): `HUDControlImpl.GMapRGS`, `Kombi_HUD_IZ.GMapIZ`, `MapRenderTask_Kombi_HUD_IZ` @0x365e54: render de mapa/IZ para KOMBI/HUD. Strings **[V]**; función exacta **[S]**.

HmiMain: `CPxyHUD_Terminal` con factory `m_FactoryInstID_Kombi`; sus propiedades son solo `CAdjustHUD` y `CHUDSelection`; `CStHUDController` es el menú de ajustes del HUD. **[V]** (`04_analysis/HmiMain_dynamic_symbols.json`).

### ¿Puede un plugin en HmiMain inyectar?
- En HmiMain no hay proxy de dibujo listo, así que no basta con llamar a una API existente. **[V]**
- Opción A: abrir desde el plugin una conexión MOST propia al FBlock HUD_Terminal (los ids de FBlock/función siguen sin conocerse: hay que extraerlos de las tablas `CHBMOSTDeviceProxy` de HUDControl) y crear **instancias propias** (una sesión distinta de TOPFRAME_*). Riesgo: al conectar, HUDControl hace `re-init` y `createHUDInstancesForNavi`, con posible choque de sesiones y visibilidad. Con la RG nativa inactiva, HUDControl debería dejar el terminal libre. **[S]**
- Opción B: inyectar en el proceso de nav (no es nuestro proceso; más riesgo). Descartada.
- Opción C (E9x sin HUD): el KOMBI del E9x no tiene terminal gráfico, solo texto Check-Control. Aporta poco. **[S]**

### 2b. Desensamblado SH4 (2ª pasada, 2026-12-02)
Primera pasada con un desensamblador SH mínimo propio (descartado; luego capstone, ver `tools/re_sh4/`). VA = offset + 0x8040000 en el segmento de código de CicHighEceUsaSecond.
- `CPRgsHUDRenderer::processEvent` @VA 0x89c9bd0 **[V]**. Evento HB: `+20` = REASON (u32), `+24` = FBlockKey (u16), `+26` = Function (u16) (se ve en el printf "log dev event, REASON/FBlockKey/Function"). Después hace `(FBlockKey >> 8) == 0x82` (literal @0x89c9c38) antes de registrar "HUDTerminal EVENT : FuncID". **[V]** el código; **[S]** que 0x82 sea el FBlockID MOST real de HUD_Terminal (podría ser una clave interna del framework HB). Verificarlo con la captura MOST.
- Tabla de trazas de métodos de `CPRgsHUDRenderer` @VA 0x89d4410 **[V]**: Constructor, getInstance, initHUDForNavi, processEvent_LogDevInfo, processHUDInfoEventRESULT, onHUDSelection(STATUS), createHUDInstance, setBargraphAttributes, setVisibility{TopFrame, ComingInfo, Distance, GuideIcon(2), JunctionView, Bargraph, Unit, DecreasingArrow1/2, LaneGuidance}, switchVisibility{GuideIcon1/2, JunctionView1/2, TopFrame(2)}, setRouteGuideState, setDistance, setTurnToStreet, setSignPostDescription, **drawVectorGraphic**, drawCircularArc, getCoding, onKombi_DisplaySelectionUpdate, onCreateInstanceRESULTACK, addAllItemsToFrame, onTextareaSetTextRESULTACK, reInitKombi, **setManeuver**, onIzShownUpdate. Es la API interna que replicaríamos en el plugin.
- Los ids de función MOST (CreateInstance, ImageAddPolygon…) siguen **sin** sacar: no hay strings de proxy y la dispatch es genérica. Siguiente paso: Ghidra (procesador SuperH4 LE), seguir `createHUDInstance` y `drawVectorGraphic` hasta la llamada de envío del proxy y leer las constantes (FBlockID/InstID/FktID/OpType).
- Tercera pasada con **capstone 5.0.7 (`CS_ARCH_SH`, SH4A LE)**, scripts en `tools/re_sh4/`:
  - `setBargraphAttributes` @0x89c9ff4: obtiene el proxy del terminal en `this+0xafc → +12 → +0x2870` (getter @0x89f4942; otro objeto en `+0x2abc` @0x89f4956) y llama a setters por instancia, p. ej. @0x89f1504/1578/2164/22bc/2414. Todos llaman a `0x8f5ad64(proxy, instID, attrIdx, 8, …)` con attrIdx 0/1/3/6… y luego "commit" @0x8f5d2b8 y @0x8f5d9f8 (bucle genérico de `CHBLogFuncMethod.cpp`). **[V]**
  - Conclusión: el renderer **no** lleva FktIDs MOST como constantes. Usa un modelo genérico de "métodos/atributos de log-device" del framework HB, y los FktID/OpType se resuelven en el proxy o el framework. **[V]** para el código visto; **[S]** que la tabla esté en el ctor del proxy.
  - Siguiente paso: localizar el ctor del objeto en `+0x2870` (CHBLogFuncMethod por función) y su tabla de inicialización, o seguir `0x8f5c370` (envío por atributo) hasta la capa MOST. Alternativa más barata: la captura MOST en el coche.
- **Cuarta pasada: tabla de FktIDs del proxy HUD_Terminal (capstone) [V]**
  - Ctor del proxy @0x89f54ec, tamaño 0x4228 (`new(0x4228)` @0x89c615a). Lo crea una fábrica por nombre de log-device en @0x89c6140–0x89c616e, desde el ctor de `CPLrHUDRenderer.cpp`. **Ni el FBlockID ni el InstID están hardcodeados**: los resuelve el registro HB a partir del nombre/config. El `0x82` de processEvent sigue siendo el candidato (ver arriba).
  - Cada función es un objeto `CHBLogFuncMethod` con el FktID en `+24` (u16) y una máscara de OpTypes en `+28` (0x2740 o 0x2640; **[S]** bits de OpType permitidos).
  - Mapa miembro → FktID (offset en el proxy: FktID): +108: 0x200, +0x304: 0x201, +0x56c: 0x203, +0x78c: 0x204, +0x9c0: 0x205, +0xbf4: 0x20e, +0xe2c: 0x210, +0x1094: 0x211, +0x132c: 0x215, +0x15ac: 0x218, +0x17e4: 0x219, +0x1a1c: 0x21b, +0x1c54: 0x21c, +0x1e8c: 0x21d, +0x2138: 0x21e, +0x2400: 0x21f, +0x2650: 0x220, +0x2870: 0x226, +0x2abc: 0x227, +0x2d0c: 0x229, +0x2fd4: 0x22b, +0x323c: 0x247, +0x3414: 0x300, +0x3640: 0xC00, +0x3890: 0xC01, +0x3a34: 0xC03, +0x3ce4: 0xC04, +0x3f34: 0xC05.
  - Getters (this+off) @0x89f4802…0x89f49f6, uno cada 0x14 bytes, en ese mismo orden.
  - Uso por método del renderer (heurística: getters llamados dentro de la función; **[S]** fiabilidad media):

    | método renderer | FktID usados | nombre MOST probable |
    |---|---|---|
    | createHUDInstance | 0x226, 0x229 | CreateInstance (+ atributos) [S] |
    | onCreateInstanceRESULTACK | 0x22b | FrameAddItem [S] |
    | set/switchVisibility* | 0x20e | SetVisibility/SwitchVisibility [S] |
    | setDistance, setTurnToStreet, addAllItemsToFrame | 0x210 | TextareaSetText [S] |
    | drawVectorGraphic | 0x21e | ImageAddPolygon [S] |
    | setBargraphAttributes | 0x204 | Bargraph/Potentiometer attr [S] |
    | onHUDSelectionSTATUS | 0x203 | HUDSelection [S] |
    | reInitKombi | 0x220 | ImageRemoveAllItems/reset [S] |
    | processEvent_LogDevInfo | 0xC01 | ¿HudTerminalInitialized? [S] |
  - Confirmar los nombres con la captura MOST (FktID visible en cada trama) o siguiendo cada `on…RESULTACK` hasta su FktID.

- **Quinta pasada: nombres confirmados por las rutas RESULT/ERROR [V]**
  - Despacho por FktID en `processHUDInfoEventRESULT` @0x89c85c4: búsqueda binaria sobre `Function` (evento +26) → stub por FktID (@0x89c7bc4…0x89c83f8). Cada stub llama al slot de vtable del renderer según OpType (evento +20): dos slots por FktID, consecutivos desde vtbl+204 (0x200) hasta vtbl+412 (0xC03). Vtable primaria de `CPRgsHUDRenderer` @0x9ad6238.
  - Siete FktIDs tienen en su slot de ERROR un thunk que incrementa un contador u8 en `this+0xBA2…0xBA8` y, con más de 4 errores, salta a 0x89c9700. Ahí se imprime `"%dst re-init: mCreateInstanceErrorCount=%d, mSetVisibilityErrorCount=%d, mSwitchVisibilityErrorCount=%d, mTextareaSetTextErrorCount=%d, mImageAddPolygonErrorCount=%d, mPotentiometerSetValueErrorCount=%d, mFrameAddItemErrorCount=%d"` cargando los argumentos de 0xBA2, 0xBA3 … 0xBA8 **en ese orden** (@0x89c972a–0x89c9782). Esto fija los nombres:

    | FktID | contador | función MOST HUD_Terminal |
    |---|---|---|
    | **0x200** | 0xBA2 | **CreateInstance** |
    | **0x204** | 0xBA3 | **SetVisibility** |
    | **0x20E** | 0xBA4 | **SwitchVisibility** |
    | **0x210** | 0xBA5 | **TextareaSetText** |
    | **0x21D** | 0xBA6 | **ImageAddPolygon** |
    | **0x227** | 0xBA7 | **PotentiometerSetValue** (bargraph de distancia) |
    | **0x22B** | 0xBA8 | **FrameAddItem** |

    Thunks: 0x89c99a4 (BA2), 0x89c9974 (BA3), 0x89c9944 (BA4), 0x89c9914 (BA5), 0x89c98e4 (BA6), 0x89c98b4 (BA7), 0x89c9884 (BA8).
  - Esto **corrige** la tabla heurística anterior: 0x210 no es CreateInstance sino TextareaSetText, y ImageAddPolygon es 0x21D (no 0x21E). Los demás FktIDs (0x201, 0x203, 0x205, 0x211, 0x215, 0x218, 0x219, 0x21B, 0x21C, 0x21E, 0x21F, 0x220, 0x226, 0x229, 0x247, 0x300, 0xC0x) no tienen contador. Siguen sin nombre **[S]**; probables ImageAddBitmap/ImageGetSize/ImageRemoveAllItems/HUDSelection/AdjustHUD. `processHUDInfoEventERROR` (@0x89c8500) trata aparte 0xC04/0xC05 con "Error in function: 0x%X". `onImageRemoveAllItemsRESULTACK` aparece cerca de 0xC05 **[S]**.
  - Para pintar flecha + distancia + calle basta con: CreateInstance (0x200), FrameAddItem (0x22B), SetVisibility/SwitchVisibility (0x204/0x20E), TextareaSetText (0x210), ImageAddPolygon (0x21D) y, opcionalmente, PotentiometerSetValue (0x227) para la barra. El formato de payload sigue **[S]**: hay que capturarlo.
- En HmiMain, `CPxyHUD_Terminal::m_FactoryInstID_Kombi` @0x92e8e60 está en BSS (se rellena en runtime); solo tiene ajustes. **[V]**

## 3. Conocimiento público
- Proyecto NBT/iD6 de la Supra (Sq00ky/Supra-iDrive6-Android-Auto): según el foro, el daemon parsea el canal de navegación de AA y dibuja gráficos/direcciones propios en KOMBI y HUD (en la J29 por SOME/IP). No está confirmado en el README. Idea reutilizable: usar el ENUM de AA y dibujar símbolos propios. Licencia no comercial: no copiar código. https://www.supramkv.com/threads/native-android-auto-development-thread.40293/ , https://www.supramkv.com/threads/native-android-auto-development-thread.40293/post-641282
- No encontré documentación pública de los ids MOST/K-CAN de la flecha del HUD en CIC (búsqueda rápida). **[S]** En E60/F10 el HUD cuelga de CAN/FlexRay y lo alimenta un gateway (KOMBI/ZGM) desde el FBlock MOST.
- Modelo de datos de referencia para maniobras/rotondas (Google Nav SDK TBT feed): https://developers.google.com/maps/documentation/navigation/android-sdk/tbt-feed

## 4. Matriz de hardware (**[M]/[S]**, verificar)

| Coche | HUD opcional | KOMBI con flecha de nav |
|---|---|---|
| E60/E61 (CIC 2008-10) | Sí (SA 610) | KOMBI no gráfico; flecha solo en el HUD [M] |
| E63/E64 | Sí | igual que E60 [M] |
| E70/E71 X5/X6 | Sí ("E70-HUD problem" en el firmware) | no [M] |
| E9x | No | KOMBI no gráfico (texto CC): sin flecha [M] |
| E84/E87/E89 | No | no [M] |
| F01/F02, F07, F10/F11 (CIC) | Sí | KOMBI "Black Panel" (6WA) muestra flecha/lista [M]; roles L6/L7 en el firmware |
| F25 X3 (CIC) | Sí (más tarde) | KOMBI básico [M] |

## 5. Capturas y pruebas necesarias (F10 o E60 con HUD)
1. Traza MOST (o log HBMOSTDevice) durante un guiado nativo: FBlockID/InstID de HUD_Terminal, ids de función de CreateInstance/ImageAddPolygon/TextareaSetText, payloads.
2. Log de `HUDControl` en nivel debug (strings de arriba) para ver la secuencia init→draw.
3. Coding `GUIDING_KOMBI_HUD` y `COMINGSTREET_KOMBI_HUD` del coche de prueba.
4. Con la RG nativa apagada: ¿HUDControl libera las instancias? (`setRouteGuideState`).
5. Lado AA: build experimental que solo anuncia NavigationStatus ENUM y loguea 0x8003–0x8005, sin tocar MOST. Se puede probar en el E9x del usuario.
6. Offline, sin coche: extraer las tablas de función de `CHBMOSTDeviceProxy` de HUD_Terminal en CicHighEceUsaSecond (desensamblado alrededor de 0x1a99ba0).

## Ruta recomendada
1. AA: anunciar NavigationStatus tipo ENUM y loguear (se puede probar en el E9x).
2. RE offline de los ids de HUD_Terminal.
3. Captura MOST en un F10/E60 con HUD.
4. Prototipo: el plugin crea una instancia propia en HUD_Terminal y dibuja unos 18 iconos vectoriales propios según `event/side/turn_number`, más distancia y calle con TextareaSetText, solo si `CPxyNavigationInfo::StatusGuidance` está inactivo.

## 6. Cómo hacer la captura (opciones)
De más barata a más cara:

1. **Traza del propio CIC (sin hardware, recomendada primero).** HUDControl ya tiene trazas útiles: `HUDTerminal EVENT : FuncID = 0x%x`, `sending to MOST: dist=%s unit=%s`, `log dev event, REASON/FBlockKey/Function` y el `re-init` con los contadores. Subiendo el nivel de traza HB del componente `hudcontrol`, salen por el log del CIC (mismo mecanismo que los `CICMC…LOGFILE.DAT` del USB). Da el FBlockKey real (¿0x82?), la secuencia de FktIDs y los textos; **no** da los bytes de payload. Pendiente: averiguar offline cómo se activa esa traza.
2. **Hook propio en el CIC (sin hardware).** El plugin vive en HmiMain y no ve el tráfico del proceso de nav. Haría falta un programa aparte que escuche la capa MOST de QNX (driver/resource manager que usan ambos procesos). Da los bytes reales (FBlock, InstID, FktID, OpType, payload). Requiere RE extra del canal y confirmar que escuchar no rompe nada.
3. **Sniffer MOST25 óptico por hardware** (tipo OptoLyzer) en el anillo. Lo más fiable y completo; equipo caro y difícil de conseguir.

Sesión de prueba, sea cual sea el método:
1. Coche con HUD y KOMBI compatible (F10/F01 o E60 con HUD; el E9x no sirve).
2. Guiado **nativo** del CIC: 2–3 giros, una rotonda y una salida de autopista.
3. Cambiar en el menú del HUD lo que se muestra (provoca HUDSelection/AdjustHUD).
4. Guardar log/captura y la codificación (`GUIDING_KOMBI_HUD`, `COMINGSTREET_KOMBI_HUD`).

Objetivo: la secuencia CreateInstance (0x200) → FrameAddItem (0x22B) → ImageAddPolygon (0x21D) / TextareaSetText (0x210), con sus bytes, para replicarla desde el plugin.
