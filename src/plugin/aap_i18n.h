#ifndef AAP_I18N_H
#define AAP_I18N_H
/* UI localisation from the CIC's own language setting.
 *
 * Source: RHMI data model mmi.language (raDataRequestModel 231 in AAPlugin.xml), the
 * same data-update mechanism as vehicle.location; no HmiMain addresses, so it works on
 * every profile (approach from PR #38 by 0lfu). See onLanguage() in AAPlugin.cpp.
 * Numbering: the values where the IBA ELanguage switch (0x082bc844) and the NCS
 * coding list agree are mapped: 1 de, 2/3 en, 4 es, 5 it, 6 fr, 7 nl, 17 pt, plus the
 * values a car log confirmed: 8 nl (C13 E9x B1009-500-1019C set to Dutch reports 8) and
 * 18 pl (seen in a car). 15 fr-CA and 16 es-US: HmiMain B1107-501-1123S numbers its
 * text files (CHmiZipTextDatabase::filenameForLanguage) like mmi.language (8 nl-NL,
 * 14 ru, 17 pt and 18 pl sit where the car logs and the coding table put them), and
 * its coding table maps franzoesisch_can to 15 and spanisch_us to 16. The raw number
 * is always logged ("CIC language (mmi.language)").
 *
 * The English texts in the code are the keys, so internal str_eq() comparisons
 * keep working: only text sent to the HMI models is translated. This file is
 * UTF-8 without BOM (build.py checks it): ui() sends the texts as UTF-16, so
 * accents show. Table generated from a row list (en, es, de, fr, it, nl, pt, pl, ru). */

enum AapLang { AAP_EN = 0, AAP_ES, AAP_DE, AAP_FR, AAP_IT, AAP_NL, AAP_PT, AAP_PL, AAP_RU, AAP_LANGS };

/* .bss (no static ctors on the CIC): 0 = English until read. */
static volatile int g_lang;        /* AapLang */
static int g_lang_raw;             /* last mmi.language value (0 = none yet) */

static int aap_lang_from_cic(int e) {
    switch (e) {
    case 1: return AAP_DE;
    case 4: return AAP_ES;
    case 5: return AAP_IT;
    case 6: return AAP_FR;
    case 7: return AAP_NL;
    case 8: return AAP_NL;      /* car log: C13 E9x (B1009-500-1019C), CIC set to Dutch, mmi.language = 8 */
    case 14: return AAP_RU;     /* HmiMain text file number (see above), not seen in a car yet */
    case 15: return AAP_FR;     /* fr-CA */
    case 16: return AAP_ES;     /* es-US */
    case 17: return AAP_PT;
    case 18: return AAP_PL;     /* seen in a car (see above) */
    default: return AAP_EN;
    }
}

#ifdef AAP_TEXT_SIZE
/* Load once on the HMI language callback. Publish only complete, matching rows. */
static char aap_text_data[AAP_TEXT_SIZE];
static const char* kAapTexts[] = {
#define AAP_ROW(en, es, de, fr, it, nl, pt, pl, ru) 0
#else
#define AAP_ROW(en, es, de, fr, it, nl, pt, pl, ru) \
    en "\0" es "\0" de "\0" fr "\0" it "\0" nl "\0" pt "\0" pl "\0" ru
static const char* const kAapTexts[] = {
#endif
 AAP_ROW("Starting AA 10%", "Arrancando AA 10%", "AA startet 10%", "Démarrage AA 10%", "Avvio AA 10%", "AA starten 10%", "A iniciar AA 10%", "Uruchamianie AA 10%", "Запуск AA 10%"),
 AAP_ROW("Waiting for phone 20%", "Esperando móvil 20%", "Warte auf Telefon 20%", "Attente du téléphone 20%", "Attesa telefono 20%", "Wachten op telefoon 20%", "A aguardar telemóvel 20%", "Czekam na telefon 20%", "Ожидание телефона 20%"),
 AAP_ROW("Connecting phone 30%", "Conectando móvil 30%", "Verbinde Telefon 30%", "Connexion du téléphone 30%", "Connessione telefono 30%", "Telefoon verbinden 30%", "A ligar telemóvel 30%", "Łączenie telefonu 30%", "Подключение телефона 30%"),
 AAP_ROW("Preparing video 50%", "Preparando vídeo 50%", "Video vorbereiten 50%", "Préparation vidéo 50%", "Preparazione video 50%", "Video voorbereiden 50%", "A preparar vídeo 50%", "Przygotowanie wideo 50%", "Подготовка видео 50%"),
 AAP_ROW("Preparing music 70%", "Preparando música 70%", "Musik vorbereiten 70%", "Préparation musique 70%", "Preparazione musica 70%", "Muziek voorbereiden 70%", "A preparar música 70%", "Przygotowanie muzyki 70%", "Подготовка музыки 70%"),
 AAP_ROW("Opening AA 90%", "Abriendo AA 90%", "AA öffnen 90%", "Ouverture AA 90%", "Apertura AA 90%", "AA openen 90%", "A abrir AA 90%", "Otwieranie AA 90%", "Открытие AA 90%"),
 AAP_ROW("AA connected 100%", "AA conectado 100%", "AA verbunden 100%", "AA connecté 100%", "AA connesso 100%", "AA verbonden 100%", "AA ligado 100%", "AA połączone 100%", "AA подключено 100%"),
 AAP_ROW("Reconnecting phone", "Reconectando móvil", "Telefon erneut verbinden", "Reconnexion du téléphone", "Riconnessione telefono", "Telefoon opnieuw verbinden", "A voltar a ligar o telemóvel", "Ponowne łączenie telefonu", "Переподключение телефона"),
 AAP_ROW("AA disconnected", "AA desconectado", "AA getrennt", "AA déconnecté", "AA disconnesso", "AA niet verbonden", "AA desligado", "AA rozłączone", "AA отключено"),
 AAP_ROW("Check the phone cable", "Revisa el cable del móvil", "Telefonkabel prüfen", "Vérifiez le câble du téléphone", "Controlla il cavo del telefono", "Controleer de telefoonkabel", "Verifique o cabo do telemóvel", "Sprawdź kabel telefonu", "Проверьте кабель телефона"),
 AAP_ROW("USB off: restart the CIC", "USB apagado: reinicia el CIC", "USB aus: CIC neu starten", "USB coupé : redémarrez le CIC", "USB spento: riavvia il CIC", "USB uit: herstart de CIC", "USB desligado: reinicie o CIC", "USB wyłączone: uruchom CIC ponownie", "USB отключён: перезапустите CIC"),
 AAP_ROW("Unable to start AA", "No se pudo iniciar AA", "AA konnte nicht starten", "Démarrage AA impossible", "Avvio AA non riuscito", "AA starten mislukt", "Não foi possível iniciar AA", "Nie można uruchomić AA", "Не удалось запустить AA"),
 AAP_ROW("Unable to show AA", "No se pudo mostrar AA", "AA kann nicht angezeigt werden", "Affichage AA impossible", "Impossibile mostrare AA", "AA weergeven mislukt", "Não foi possível mostrar AA", "Nie można wyświetlić AA", "Не удалось показать AA"),
 AAP_ROW("Connect the phone via USB...", "Conecta el móvil por USB...", "Telefon per USB verbinden...", "Branchez le téléphone en USB...", "Collega il telefono via USB...", "Sluit de telefoon aan via USB...", "Ligue o telemóvel por USB...", "Podłącz telefon przez USB...", "Подключите телефон по USB..."),
 AAP_ROW("Closing previous video, wait a few seconds", "Cerrando vídeo anterior, espera unos segundos", "Vorheriges Video wird beendet, bitte warten", "Fermeture de la vidéo précédente, patientez", "Chiusura video precedente, attendi qualche secondo", "Vorige video wordt gesloten, even geduld", "A fechar o vídeo anterior, aguarde", "Zamykanie poprzedniego wideo, poczekaj chwilę", "Закрытие прежнего видео, подождите"),
 AAP_ROW("libcicaa.so missing (install)", "Falta libcicaa.so (instalar)", "libcicaa.so fehlt (installieren)", "libcicaa.so manquant (installer)", "Manca libcicaa.so (installare)", "libcicaa.so ontbreekt (installeren)", "Falta libcicaa.so (instalar)", "Brak libcicaa.so (zainstaluj)", "Нет libcicaa.so (установите)"),
 AAP_ROW("Could not load libcicaa.so", "No se pudo cargar libcicaa.so", "libcicaa.so konnte nicht geladen werden", "Impossible de charger libcicaa.so", "Impossibile caricare libcicaa.so", "Kan libcicaa.so niet laden", "Não foi possível carregar libcicaa.so", "Nie można załadować libcicaa.so", "Не удалось загрузить libcicaa.so"),
 AAP_ROW("libcicaa.so incompatible", "libcicaa.so incompatible", "libcicaa.so inkompatibel", "libcicaa.so incompatible", "libcicaa.so incompatibile", "libcicaa.so niet compatibel", "libcicaa.so incompatível", "libcicaa.so niezgodna", "libcicaa.so несовместима"),
 AAP_ROW("Already running", "Ya en marcha", "Läuft bereits", "Déjà en cours", "Già in esecuzione", "Draait al", "Já em execução", "Już działa", "Уже запущено"),
 AAP_ROW("Error starting AA", "Error arrancando AA", "Fehler beim Starten von AA", "Erreur au démarrage d'AA", "Errore avvio AA", "Fout bij starten AA", "Erro ao iniciar AA", "Błąd uruchamiania AA", "Ошибка запуска AA"),
 AAP_ROW("Error creating thread", "Error creando hilo", "Fehler beim Erstellen des Threads", "Erreur de creation du thread", "Errore creazione thread", "Fout bij maken thread", "Erro ao criar thread", "Błąd tworzenia wątku", "Ошибка создания потока"),
 AAP_ROW("Could not load the patched DSP (reinstall)", "No se pudo cargar el DSP parcheado (reinstalar)", "Gepatchter DSP nicht ladbar (neu installieren)", "Impossible de charger le DSP modifié (réinstaller)", "Impossibile caricare il DSP modificato (reinstallare)", "Gepatchte DSP niet geladen (opnieuw installeren)", "Não foi possível carregar o DSP (reinstalar)", "Nie można załadować zmodyfikowanego DSP (zainstaluj ponownie)", "Изменённый DSP не загружен (переустановите)"),
 AAP_ROW("Wrong HMI thread", "Hilo HMI distinto", "Falscher HMI-Thread", "Mauvais thread HMI", "Thread HMI errato", "Verkeerde HMI-thread", "Thread HMI errado", "Niewłaściwy wątek HMI", "Неверный поток HMI"),
 AAP_ROW("Different HmiMain: not compatible", "HmiMain distinto: no compatible", "Anderes HmiMain: nicht kompatibel", "HmiMain different : incompatible", "HmiMain diverso: non compatibile", "Andere HmiMain: niet compatibel", "HmiMain diferente: incompatível", "Inny HmiMain: niezgodny", "Другой HmiMain: не поддерживается"),
 AAP_ROW("CIC video services missing", "Faltan servicios de vídeo del CIC", "CIC-Videodienste fehlen", "Services vidéo du CIC absents", "Servizi video del CIC mancanti", "CIC-videodiensten ontbreken", "Faltam serviços de vídeo do CIC", "Brak usług wideo CIC", "Нет видеослужб CIC"),
 AAP_ROW("Unexpected service layout", "Layout de servicios distinto", "Unerwartete Dienststruktur", "Structure des services inattendue", "Struttura servizi inattesa", "Onverwachte dienstindeling", "Estrutura de serviços inesperada", "Nieoczekiwany układ usług", "Неизвестная структура служб"),
 AAP_ROW("Could not register listener", "No se pudo registrar listener", "Listener konnte nicht registriert werden", "Impossible d'enregistrer l'écouteur", "Impossibile registrare il listener", "Kan listener niet registreren", "Não foi possível registar o listener", "Nie można zarejestrować listenera", "Не удалось добавить обработчик"),
 AAP_ROW("Property subscription failed", "Suscripción de propiedades falló", "Eigenschaftsabo fehlgeschlagen", "Échec de l'abonnement aux propriétés", "Sottoscrizione proprietà fallita", "Abonnement op eigenschappen mislukt", "Subscrição de propriedades falhou", "Subskrypcja właściwości nieudana", "Ошибка подписки на свойство"),
 AAP_ROW("Video screen busy with another source", "Pantalla de vídeo ocupada por otra fuente", "Videobild von anderer Quelle belegt", "Écran vidéo occupé par une autre source", "Schermo video occupato da un'altra sorgente", "Videoscherm bezet door andere bron", "Ecrã de vídeo ocupado por outra fonte", "Ekran wideo zajęty przez inne źródło", "Экран занят другим источником"),
 AAP_ROW("Unexpected video table", "Tabla de vídeo distinta", "Unerwartete Videotabelle", "Table vidéo inattendue", "Tabella video inattesa", "Onverwachte videotabel", "Tabela de vídeo inesperada", "Nieoczekiwana tabela wideo", "Неизвестная таблица видео"),
 AAP_ROW("Waiting for video route", "Esperando ruta de vídeo", "Warte auf Videopfad", "Attente du chemin vidéo", "In attesa del percorso video", "Wachten op videoroute", "A aguardar rota de vídeo", "Czekam na trasę wideo", "Ожидание видеоканала"),
 AAP_ROW("Video route changed by another client", "Ruta de vídeo cambiada por otro cliente", "Videopfad von anderem Client geändert", "Chemin vidéo modifié par un autre client", "Percorso video cambiato da un altro client", "Videoroute gewijzigd door andere client", "Rota de vídeo alterada por outro cliente", "Trasa wideo zmieniona przez innego klienta", "Видеоканал изменён другой программой"),
 AAP_ROW("Video restore failed; restart the CIC", "Fallo restaurando vídeo; reinicia el CIC", "Video-Wiederherstellung fehlgeschlagen; CIC neu starten", "Échec de restauration vidéo ; redémarrez le CIC", "Ripristino video fallito; riavvia il CIC", "Video herstellen mislukt; herstart de CIC", "Falha ao restaurar vídeo; reinicie o CIC", "Przywracanie wideo nieudane; uruchom ponownie CIC", "Видео не восстановлено; перезапустите CIC"),
 AAP_ROW("Could not start cicaalive", "No se pudo arrancar cicaalive", "cicaalive konnte nicht gestartet werden", "Impossible de démarrer cicaalive", "Impossibile avviare cicaalive", "Kan cicaalive niet starten", "Não foi possível iniciar cicaalive", "Nie można uruchomić cicaalive", "Не удалось запустить cicaalive"),
 AAP_ROW("cicaalive ended before showing video", "cicaalive terminó antes de mostrar vídeo", "cicaalive vor Videoanzeige beendet", "cicaalive s'est arrêté avant la vidéo", "cicaalive terminato prima del video", "cicaalive gestopt voor video zichtbaar was", "cicaalive terminou antes do vídeo", "cicaalive zakończył się przed pokazaniem wideo", "cicaalive завершился до показа видео"),
 AAP_ROW("Action outside the HMI thread", "Acción fuera del hilo HMI", "Aktion außerhalb des HMI-Threads", "Action hors du thread HMI", "Azione fuori dal thread HMI", "Actie buiten HMI-thread", "Ação fora do thread HMI", "Akcja poza wątkiem HMI", "Действие вне потока HMI"),
 AAP_ROW("Callback outside the HMI thread", "Callback fuera del hilo HMI", "Callback außerhalb des HMI-Threads", "Callback hors du thread HMI", "Callback fuori dal thread HMI", "Callback buiten HMI-thread", "Callback fora do thread HMI", "Callback poza wątkiem HMI", "Вызов вне потока HMI"),
 AAP_ROW("cicaalive missing (reinstall)", "Falta cicaalive (reinstalar)", "cicaalive fehlt (neu installieren)", "cicaalive manquant (réinstaller)", "Manca cicaalive (reinstallare)", "cicaalive ontbreekt (opnieuw installeren)", "Falta cicaalive (reinstalar)", "Brak cicaalive (zainstaluj ponownie)", "Нет cicaalive (переустановите)"),
 AAP_ROW("Video layer busy with another client", "Capa de vídeo ocupada por otro cliente", "Videoebene von anderem Client belegt", "Couche vidéo occupée par un autre client", "Livello video occupato da un altro client", "Videolaag bezet door andere client", "Camada de vídeo ocupada por outro cliente", "Warstwa wideo zajęta przez innego klienta", "Видеослой занят другой программой"),
 AAP_ROW("HMI thread not verified", "Hilo HMI no verificado", "HMI-Thread nicht verifiziert", "Thread HMI non vérifié", "Thread HMI non verificato", "HMI-thread niet geverifieerd", "Thread HMI não verificado", "Wątek HMI niezweryfikowany", "Поток HMI не проверен"),
 AAP_ROW("CIC thread not verified.", "Hilo del CIC no verificado.", "CIC-Thread nicht verifiziert.", "Thread du CIC non vérifié.", "Thread del CIC non verificato.", "CIC-thread niet geverifieerd.", "Thread do CIC não verificado.", "Wątek CIC niezweryfikowany.", "Поток CIC не проверен."),
 AAP_ROW("cicaalive not installed.", "Falta cicaalive instalado.", "cicaalive ist nicht installiert.", "cicaalive n'est pas installé.", "cicaalive non installato.", "cicaalive is niet geïnstalleerd.", "cicaalive não está instalado.", "cicaalive nie jest zainstalowany.", "cicaalive не установлен."),
 AAP_ROW("CIC not responding; restart the CIC.", "El CIC no responde; reinicia el CIC.", "CIC reagiert nicht; CIC neu starten.", "Le CIC ne répond pas ; redémarrez-le.", "Il CIC non risponde; riavvia il CIC.", "De CIC reageert niet; herstart de CIC.", "O CIC não responde; reinicie o CIC.", "CIC nie odpowiada; uruchom ponownie CIC.", "CIC не отвечает; перезапустите CIC."),
 AAP_ROW("CIC not responding.", "El CIC no responde.", "CIC reagiert nicht.", "Le CIC ne répond pas.", "Il CIC non risponde.", "De CIC reageert niet.", "O CIC não responde.", "CIC nie odpowiada.", "CIC не отвечает."),
 AAP_ROW("Cannot communicate with the CIC.", "No se puede comunicar con el CIC.", "Keine Kommunikation mit dem CIC.", "Communication impossible avec le CIC.", "Impossibile comunicare con il CIC.", "Kan niet communiceren met de CIC.", "Não é possível comunicar com o CIC.", "Brak komunikacji z CIC.", "Нет связи с CIC."),
 AAP_ROW("Could not complete the operation.", "No se pudo completar la operación.", "Vorgang konnte nicht abgeschlossen werden.", "L'opération n'a pas pu aboutir.", "Impossibile completare l'operazione.", "De bewerking kon niet worden voltooid.", "Não foi possível concluir a operação.", "Nie można ukończyć operacji.", "Не удалось выполнить операцию."),
 AAP_ROW("Unknown player.", "Reproductor desconocido.", "Unbekannter Player.", "Lecteur inconnu.", "Lettore sconosciuto.", "Onbekende speler.", "Leitor desconhecido.", "Nieznany odtwarzacz.", "Неизвестный плеер."),
 AAP_ROW("A session is active or a close is pending. Press Stop.", "Hay una sesión activa o un cierre pendiente. Pulsa Detener.", "Sitzung aktiv oder wird beendet. Stopp drücken.", "Session active ou fermeture en cours. Appuyez sur Arrêter.", "Sessione attiva o in chiusura. Premi Stop.", "Sessie actief of wordt gesloten. Druk op Stop.", "Sessão ativa ou a fechar. Prima Parar.", "Sesja aktywna lub trwa zamykanie. Naciśnij Stop.", "Сеанс активен или закрывается. Нажмите Стоп."),
 AAP_ROW("Cannot prepare another session: close pending.", "No se puede preparar otra sesión: cierre pendiente.", "Keine neue Sitzung: Beenden ausstehend.", "Nouvelle session impossible : fermeture en attente.", "Impossibile preparare un'altra sessione: chiusura in corso.", "Geen nieuwe sessie mogelijk: sluiten bezig.", "Não é possível preparar outra sessão: fecho pendente.", "Nie można przygotować nowej sesji: trwa zamykanie.", "Новый сеанс невозможен: ожидание закрытия."),
 AAP_ROW("Preparing player...", "Preparando reproductor...", "Player wird vorbereitet...", "Préparation du lecteur...", "Preparazione lettore...", "Speler voorbereiden...", "A preparar o leitor...", "Przygotowanie odtwarzacza...", "Подготовка плеера..."),
 AAP_ROW("Stopping and releasing resources...", "Deteniendo y liberando recursos...", "Stoppe und gebe Ressourcen frei...", "Arret et libération des ressources...", "Arresto e rilascio risorse...", "Stoppen en bronnen vrijgeven...", "A parar e a libertar recursos...", "Zatrzymywanie i zwalnianie zasobów...", "Остановка и освобождение ресурсов..."),
 AAP_ROW("Error; resources released.", "Error; recursos liberados.", "Fehler; Ressourcen freigegeben.", "Erreur ; ressources libérées.", "Errore; risorse rilasciate.", "Fout; bronnen vrijgegeven.", "Erro; recursos libertados.", "Błąd; zasoby zwolnione.", "Ошибка; ресурсы освобождены."),
 AAP_ROW("Stopped.", "Detenido.", "Gestoppt.", "Arrêté.", "Fermato.", "Gestopt.", "Parado.", "Zatrzymano.", "Остановлено."),
 AAP_ROW("Close not confirmed. Resources held; Stop retries.", "Cierre sin confirmar. Recursos retenidos; Detener lo reintenta.", "Beenden unbestätigt. Ressourcen gehalten; Stopp wiederholt.", "Fermeture non confirmée. Ressources retenues ; Arrêter réessaie.", "Chiusura non confermata. Risorse trattenute; Stop riprova.", "Sluiten niet bevestigd. Bronnen vastgehouden; Stop probeert opnieuw.", "Fecho não confirmado. Recursos retidos; Parar tenta de novo.", "Zamknięcie niepotwierdzone. Zasoby zatrzymane; Stop ponawia.", "Закрытие не подтверждено. Ресурсы заняты; Стоп - повтор."),
 AAP_ROW("The CIC refused the close. Resources held; check the logs.", "El CIC rechazó el cierre. Recursos retenidos; revisa los logs.", "CIC hat Beenden abgelehnt. Ressourcen gehalten; Logs prüfen.", "Le CIC a refusé la fermeture. Ressources retenues ; voir les logs.", "Il CIC ha rifiutato la chiusura. Risorse trattenute; vedi i log.", "De CIC weigerde het sluiten. Bronnen vastgehouden; controleer de logs.", "O CIC recusou o fecho. Recursos retidos; ver os logs.", "CIC odmówił zamknięcia. Zasoby zatrzymane; sprawdź logi.", "CIC отклонил закрытие. Ресурсы заняты; проверьте журнал."),
 AAP_ROW("Timeout waiting for CIC confirmation.", "Tiempo agotado esperando confirmación del CIC.", "Zeitüberschreitung beim Warten auf CIC.", "Délai dépassé en attendant le CIC.", "Tempo scaduto in attesa del CIC.", "Time-out bij wachten op CIC.", "Tempo esgotado a aguardar o CIC.", "Przekroczono czas oczekiwania na potwierdzenie CIC.", "CIC не подтвердил вовремя."),
 AAP_ROW("The player ended with an error; check the logs.", "El reproductor terminó con error; revisa los logs.", "Player mit Fehler beendet; Logs prüfen.", "Le lecteur s'est arrêté sur une erreur ; voir les logs.", "Il lettore è terminato con errore; vedi i log.", "De speler stopte met een fout; zie de logs.", "O leitor terminou com erro; ver os logs.", "Odtwarzacz zakończył się błędem; sprawdź logi.", "Плеер завершился с ошибкой; проверьте журнал."),
 AAP_ROW("Timeout preparing the video; closing the session.", "Tiempo agotado preparando el vídeo; cerrando sesión.", "Zeitüberschreitung bei Videostart; Sitzung wird beendet.", "Délai dépassé pour la vidéo ; fermeture de la session.", "Tempo scaduto preparando il video; chiusura sessione.", "Time-out bij voorbereiden video; sessie wordt gesloten.", "Tempo esgotado a preparar o vídeo; a fechar sessão.", "Przekroczono czas przygotowania wideo; zamykanie sesji.", "Видео не готово вовремя; закрытие сеанса."),
 AAP_ROW("Player started.", "Reproductor iniciado.", "Player gestartet.", "Lecteur démarré.", "Lettore avviato.", "Speler gestart.", "Leitor iniciado.", "Odtwarzacz uruchomiony.", "Плеер запущен."),
 AAP_ROW("Connecting audio...", "Conectando audio...", "Audio wird verbunden...", "Connexion audio...", "Connessione audio...", "Audio verbinden...", "A ligar o audio...", "Łączenie audio...", "Подключение звука..."),
 AAP_ROW("Opening video...", "Abriendo vídeo...", "Video wird geöffnet...", "Ouverture de la vidéo...", "Apertura video...", "Video openen...", "A abrir o vídeo...", "Otwieranie wideo...", "Открытие видео..."),
 AAP_ROW("Connecting display...", "Conectando pantalla...", "Anzeige wird verbunden...", "Connexion de l'écran...", "Connessione schermo...", "Scherm verbinden...", "A ligar o ecrã...", "Łączenie wyświetlacza...", "Подключение экрана..."),
 AAP_ROW("Starting video...", "Arrancando vídeo...", "Video wird gestartet...", "Demarrage de la vidéo...", "Avvio video...", "Video starten...", "A iniciar o vídeo...", "Uruchamianie wideo...", "Запуск видео..."),
 AAP_ROW("Preparing picture...", "Preparando imagen...", "Bild wird vorbereitet...", "Préparation de l'image...", "Preparazione immagine...", "Beeld voorbereiden...", "A preparar a imagem...", "Przygotowanie obrazu...", "Подготовка изображения..."),
 AAP_ROW("Waiting for the CIC...", "Esperando al CIC...", "Warte auf CIC...", "Attente du CIC...", "In attesa del CIC...", "Wachten op CIC...", "A aguardar o CIC...", "Czekam na CIC...", "Ожидание CIC..."),
 AAP_ROW("Connect", "Conectar", "Verbinden", "Connecter", "Connetti", "Verbinden", "Ligar", "Połącz", "Подключить"),
 AAP_ROW("Disconnect", "Desconectar", "Trennen", "Déconnecter", "Disconnetti", "Verbreken", "Desligar", "Rozłącz", "Отключить"),
 AAP_ROW("Switch Audio", "Cambiar audio", "Audio wechseln", "Changer audio", "Cambia audio", "Audio wisselen", "Mudar audio", "Zmień audio", "Переключатель звука"),
 AAP_ROW("Logging", "Registro", "Protokoll", "Journal", "Registro", "Logboek", "Registo", "Logowanie", "Журнал"),
 AAP_ROW("Autoconnect", "Autoconexión", "Autoverbindung", "Connexion auto", "Connessione auto", "Autoverbinden", "Ligação auto", "Autopołączenie", "Автоподключение"),
 AAP_ROW("Wi-Fi", "Wi-Fi", "WLAN", "Wi-Fi", "Wi-Fi", "Wi-Fi", "Wi-Fi", "Wi-Fi", "Wi-Fi"),
 AAP_ROW("No phone on Wi-Fi", "Sin móvil por Wi-Fi", "Kein Mobiltelefon über WLAN", "Pas de téléphone par Wi-Fi", "Nessun telefono via Wi-Fi", "Geen telefoon via wifi", "Sem telemóvel por Wi-Fi", "Brak telefonu przez Wi-Fi", "Нет телефона по Wi-Fi"),
 AAP_ROW("Wi-Fi: no dongle in the port", "Wi-Fi: no hay dongle en el puerto", "WLAN: kein Dongle im Anschluss", "Wi-Fi : pas de dongle dans le port", "Wi-Fi: nessun dongle nella porta", "Wifi: geen dongle in de poort", "Wi-Fi: sem dongle na porta", "Wi-Fi: brak dongla w gnieździe", "Wi-Fi: нет донгла в разъёме"),
 AAP_ROW("Wi-Fi: the USB stack is not up", "Wi-Fi: la pila USB no está activa", "WLAN: der USB-Stack ist nicht bereit", "Wi-Fi : la pile USB n'est pas active", "Wi-Fi: lo stack USB non è attivo", "Wifi: de USB-stack is niet actief", "Wi-Fi: a pilha USB não está ativa", "Wi-Fi: stos USB nie jest gotowy", "Wi-Fi: стек USB не запущен"),
 AAP_ROW("Wi-Fi: the dongle's Bluetooth did not open", "Wi-Fi: el Bluetooth del dongle no arrancó", "WLAN: das Bluetooth des Dongles startete nicht", "Wi-Fi : le Bluetooth du dongle n'a pas démarré", "Wi-Fi: il Bluetooth del dongle non si è avviato", "Wifi: de Bluetooth van de dongle startte niet", "Wi-Fi: o Bluetooth do dongle não arrancou", "Wi-Fi: Bluetooth dongla nie wystartował", "Wi-Fi: Bluetooth донгла не запустился"),
 AAP_ROW("Wi-Fi: the radio did not come up", "Wi-Fi: la radio no se levantó", "WLAN: das Radio kam nicht hoch", "Wi-Fi : la radio n'est pas montée", "Wi-Fi: la radio non si è avviata", "Wifi: de radio startte niet op", "Wi-Fi: o rádio não arrancou", "Wi-Fi: radio nie wstała", "Wi-Fi: радио не запустилось"),
 AAP_ROW("Wi-Fi: the port could not be opened", "Wi-Fi: no se pudo abrir el puerto", "WLAN: der Anschluss konnte nicht geöffnet werden", "Wi-Fi : le port n'a pas pu être ouvert", "Wi-Fi: non è stato possibile aprire la porta", "Wifi: de poort kon niet worden geopend", "Wi-Fi: não foi possível abrir a porta", "Wi-Fi: nie udało się otworzyć portu", "Wi-Fi: не удалось открыть порт"),
 AAP_ROW("Wi-Fi: the phone refused the projection", "Wi-Fi: el móvil rechazó la proyección", "WLAN: das Telefon hat die Projektion abgelehnt", "Wi-Fi : le téléphone a refusé la projection", "Wi-Fi: il telefono ha rifiutato la proiezione", "Wifi: de telefoon weigerde de projectie", "Wi-Fi: o telemóvel recusou a projeção", "Wi-Fi: telefon odrzucił projekcję", "Wi-Fi: телефон отклонил проекцию"),
 AAP_ROW("Wi-Fi: the connection did not start", "Wi-Fi: la conexión no se inició", "WLAN: die Verbindung kam nicht zustande", "Wi-Fi : la connexion n'a pas démarré", "Wi-Fi: la connessione non è partita", "Wifi: de verbinding startte niet", "Wi-Fi: a ligação não arrancou", "Wi-Fi: połączenie nie nawiązało się", "Wi-Fi: соединение не запустилось"),
 AAP_ROW("Waiting for the phone on Wi-Fi", "Esperando el móvil por Wi-Fi", "Warten auf das Mobiltelefon über WLAN", "Attente du téléphone par Wi-Fi", "In attesa del telefono via Wi-Fi", "Wachten op de telefoon via wifi", "À espera do telemóvel por Wi-Fi", "Oczekiwanie na telefon przez Wi-Fi", "Ожидание телефона по Wi-Fi"),
 AAP_ROW("Day/Night", "Día/Noche", "Tag/Nacht", "Jour/Nuit", "Giorno/Notte", "Dag/Nacht", "Dia/Noite", "Dzień/Noc", "День/Ночь"),
 AAP_ROW("Auto (car)", "Auto (coche)", "Auto (Fahrzeug)", "Auto (voiture)", "Auto (veicolo)", "Auto (voertuig)", "Auto (carro)", "Auto (samochód)", "Авто (машина)"),
 AAP_ROW("Auto (phone)", "Auto (móvil)", "Auto (Telefon)", "Auto (téléphone)", "Auto (telefono)", "Auto (telefoon)", "Auto (telemóvel)", "Auto (telefon)", "Авто (телефон)"),
 AAP_ROW("Day", "Día", "Tag", "Jour", "Giorno", "Dag", "Dia", "Dzień", "День"),
 AAP_ROW("Night", "Noche", "Nacht", "Nuit", "Notte", "Nacht", "Noite", "Noc", "Ночь"),
 AAP_ROW("AA Audio", "Audio AA", "AA-Audio", "Audio AA", "Audio AA", "AA-audio", "Audio AA", "Audio AA", "Звук AA"),
 AAP_ROW("BT Audio", "Audio BT", "BT-Audio", "Audio BT", "Audio BT", "BT-audio", "Audio BT", "Audio BT", "Звук BT"),
 AAP_ROW(" | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Авто"),
 AAP_ROW(" | Logs ON", " | Logs ON", " | Logs AN", " | Logs ON", " | Log ON", " | Logs AAN", " | Logs ON", " | Logi WŁ.", " | Журнал ВКЛ"),
 AAP_ROW("not started", "sin iniciar", "nicht gestartet", "non démarré", "non avviato", "niet gestart", "não iniciado", "nie uruchomiono", "не запущено"),
 AAP_ROW("starting...", "arrancando...", "startet...", "démarrage...", "avvio...", "starten...", "a iniciar...", "uruchamianie...", "запуск..."),
 AAP_ROW("error creating thread", "error creando hilo", "Fehler beim Erstellen des Threads", "erreur de creation du thread", "errore creazione thread", "fout bij maken thread", "erro ao criar thread", "błąd tworzenia wątku", "ошибка создания потока"),
 AAP_ROW("AA certificate missing", "Falta certificado AA", "AA-Zertifikat fehlt", "Certificat AA manquant", "Certificato AA mancante", "AA-certificaat ontbreekt", "Falta certificado AA", "Brak certyfikatu AA", "Нет сертификата AA"),
 AAP_ROW("hu.crt/hu.key missing (put AAHU.CRT/AAHU.KEY on the USB stick and reinstall)", "falta hu.crt/hu.key (pon AAHU.CRT/AAHU.KEY en el USB y reinstala)", "hu.crt/hu.key fehlt (AAHU.CRT/AAHU.KEY auf USB legen, neu installieren)", "hu.crt/hu.key manquant (AAHU.CRT/AAHU.KEY sur la cle USB, réinstaller)", "manca hu.crt/hu.key (AAHU.CRT/AAHU.KEY sulla chiavetta, reinstallare)", "hu.crt/hu.key ontbreekt (AAHU.CRT/AAHU.KEY op USB, opnieuw installeren)", "falta hu.crt/hu.key (AAHU.CRT/AAHU.KEY na pen, reinstalar)", "Brak hu.crt/hu.key (umieść AAHU.CRT/AAHU.KEY na pendrive USB i zainstaluj ponownie)", "Нет hu.crt/hu.key (AAHU.CRT/AAHU.KEY на USB, затем переустановите)"),
 AAP_ROW("Waiting for phone on USB...", "Esperando móvil por USB...", "Warte auf Telefon an USB...", "Attente du téléphone en USB...", "In attesa del telefono via USB...", "Wachten op telefoon via USB...", "A aguardar telemóvel por USB...", "Czekam na telefon przez USB...", "Ожидание телефона на USB..."),
 AAP_ROW("No phone", "Sin móvil", "Kein Telefon", "Pas de téléphone", "Nessun telefono", "Geen telefoon", "Sem telemóvel", "Brak telefonu", "Нет телефона"),
 AAP_ROW("No USB power", "USB sin corriente", "USB ohne Strom", "USB sans courant", "USB senza corrente", "USB zonder stroom", "USB sem energia", "Brak zasilania USB", "Нет питания USB"),
 AAP_ROW("no Android Auto phone detected", "no se detectó móvil Android Auto", "kein Android-Auto-Telefon erkannt", "aucun téléphone Android Auto détecté", "nessun telefono Android Auto rilevato", "geen Android Auto-telefoon gevonden", "nenhum telemóvel Android Auto detetado", "nie wykryto telefonu z Android Auto", "телефон с Android Auto не найден"),
 AAP_ROW("Session ended", "Sesión terminada", "Sitzung beendet", "Session terminée", "Sessione terminata", "Sessie beëindigd", "Sessão terminada", "Sesja zakończona", "Сеанс завершён"),
 AAP_ROW("Session ended with error", "Sesión terminada con error", "Sitzung mit Fehler beendet", "Session terminée avec erreur", "Sessione terminata con errore", "Sessie beëindigd met fout", "Sessão terminada com erro", "Sesja zakończona błędem", "Сеанс завершён с ошибкой"),
 AAP_ROW("AA: session active", "AA: sesión activa", "AA: Sitzung aktiv", "AA : session active", "AA: sessione attiva", "AA: sessie actief", "AA: sessão ativa", "AA: sesja aktywna", "AA: сеанс активен"),
 AAP_ROW("AA: AOA accessory detected", "AA: accesorio AOA detectado", "AA: AOA-Zubehoer erkannt", "AA : accessoire AOA détecté", "AA: accessorio AOA rilevato", "AA: AOA-accessoire gevonden", "AA: acessório AOA detetado", "AA: wykryto akcesorium AOA", "AA: найден аксессуар AOA"),
 AAP_ROW("AA: phone detected, switching to AOA", "AA: móvil detectado, cambiando a AOA", "AA: Telefon erkannt, wechsle zu AOA", "AA : téléphone détecté, passage en AOA", "AA: telefono rilevato, passaggio ad AOA", "AA: telefoon gevonden, overschakelen naar AOA", "AA: telemóvel detetado, a mudar para AOA", "AA: wykryto telefon, przełączanie na AOA", "AA: телефон найден, переключение в AOA"),

};

#undef AAP_ROW

#ifdef AAP_TEXT_SIZE
static bool aap_load_texts() {
    if (kAapTexts[0]) return true;
    int fd = open(AAP_DIR "/texts.bin", 0);
    if (fd < 0) return false;
    unsigned used = 0;
    while (used < sizeof aap_text_data) {
        int n = read(fd, aap_text_data + used, sizeof aap_text_data - used);
        if (n <= 0) break;
        used += n;
    }
    char extra;
    bool complete = used == sizeof aap_text_data && read(fd, &extra, 1) == 0;
    close(fd);
    if (!complete) return false;
    unsigned hash = 2166136261U, count = 0;
    const unsigned rows = sizeof kAapTexts / sizeof kAapTexts[0];
    for (unsigned i = 0; i < used; ++i) {
        hash = (hash ^ (unsigned char)aap_text_data[i]) * 16777619U;
        if (!aap_text_data[i]) ++count;
    }
    if (hash != AAP_TEXT_HASH || count != rows * AAP_LANGS || aap_text_data[used-1]) return false;
    unsigned row = 1;
    for (unsigned i = 0, field = 0; i + 1 < used; ++i)
        if (!aap_text_data[i] && ++field % AAP_LANGS == 0)
            kAapTexts[row++] = aap_text_data + i + 1;
    kAapTexts[0] = aap_text_data;
    return true;
}
#endif

static int aap_streq(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* English key -> current language. Unknown text is returned unchanged. */
static const char* tr(const char* en) {
    int l = g_lang;
    if (!en || l <= AAP_EN || l >= AAP_LANGS) return en;
#ifdef AAP_TEXT_SIZE
    if (!kAapTexts[0]) return en;
#endif
    for (unsigned i = 0; i < sizeof kAapTexts / sizeof kAapTexts[0]; ++i) {
        const char* text = kAapTexts[i];
        if (!aap_streq(text, en)) continue;
        for (int j = 0; j < l; ++j)
            while (*text++) {}
        return text;
    }
    return en;
}

#endif
