# Auto Apps – Wenn das Radio dem Motor in die Quere kommt

Live-Demo, etwa fünf Minuten reine Timeline (plus manuelle PIN-Pausen).
Die Zeitmarken sind Sekunden ab D. Die Blöcke `auto-apps-demo` enthalten
alle ausführbaren Aktionen, der übrige Markdown-Text ist Vortragsmanuskript.
Die Datei `presentation.demo` enthält dieselben Aktionen ohne Sprechertext.

**Vorbereitung:** frisch gestarteter Client, Radio eingeschaltet, PARK,
Monitor/Video/Controller geschlossen, mindestens 100×32 Terminalzeichen.
Engine, Sensors, Multimedia und Controller müssen verfügbar sein. Keine
Änderung der Tuning-Parameter in diesem Beispiel. Für sichtbare CPU-Interferenz
vorher ein erprobtes gemeinsames CPU-Profil einstellen; bei getrennten CPUs
sind keine bestimmten Overruns zu erwarten. Mindestens eine abspielbare
Animation muss im serverseitigen Katalog verfügbar sein. Bei PIN-Abfragen
manuell authentifizieren und D drücken; der Zeitplan ist dann eingefroren.

## 0:00 – Einsteigen und losfahren

Stellen wir uns vor, wir steigen in ein modernes softwaredefiniertes Fahrzeug.
Wir haben auf der einen Seite den Antrieb, die Sensoren und Funktionen, deren
zeitlich korrektes Verhalten für die Sicherheit wichtig ist. Auf der anderen
Seite laufen Radio und Video. Und alle teilen sich dieselbe High Performance
Compute Platform. Die Auto Apps Demo auf AutoSD 10 macht diese Architektur
sichtbar. Wir schalten das Radio ein, wechseln den Sender und drehen auf.

```auto-apps-demo
# auto-apps-controls: 2
at 0 s
at 5 SPACE
at 9 +
```

Sobald wir zurücksetzen, wird die Lautstärke automatisch reduziert. Das ist
kein Tastaturtrick des Clients: Der Motor meldet seine tatsächlich eingestellte
Betriebsart über SOME/IP, und der Multimedia-Service reagiert darauf.

```auto-apps-demo
at 18 LEFT
at 29 RIGHT
at 30 RIGHT
```

Jetzt fahren wir langsam vorwärts. Der Engine-Worker braucht dabei nur die
Hälfte seines CPU-Spitzenbudgets. Bei hoher Geschwindigkeit verdoppeln wir den
synthetischen Rechenbedarf. Falls sich Radio und Motor einen CPU-Kern teilen,
können die Daten im Radio sichtbar gestört werden. Ein Container allein stellt
keine zeitliche Isolation her.

```auto-apps-demo
at 44 RIGHT
at 63 LEFT
at 75 LEFT
at 81 s
```

Die Fahrt ist beendet. Wir sind wieder im Parkmodus. Der Motor führt auch im
Stand seine synthetischen periodischen Jobs aus. Das ist unser Testaufbau,
kein Modell des realen Energieverbrauchs eines Motors.

## 1:31 – Unter die Motorhaube schauen

Der Monitor macht aus dem sichtbaren Effekt eine messbare Beobachtung.
Wir sehen Status, CPU-Anteil, RAM und Overrun-Ereignisse der drei Services.
Im Rückwärtsgang kommt diesmal die simulierte Kamera hinzu. Der Client
zeigt sie nur, wenn Monitor oder Video geöffnet sind. Sensorzustand und
Rückfahrinformation kommen aus der Root-Domäne. Das hinter uns stehende
Fahrzeug sehen wir von vorne; seine Größe und die Ultraschallabstände folgen
der tatsächlichen Bewegung. Der Parking Assistant im Controller reduziert
zunächst die Rückfahrgeschwindigkeit und stoppt dann mit Abstand zum Hindernis.
Weitere Rückfahrwünsche bleiben gesperrt. Die erste programmierte RIGHT-Aktion
quittiert den bereits erreichten HALT; die zweite fährt vorwärts. Die Kamera
bleibt aktiv, bis wir das Hindernis ausreichend weit hinter uns gelassen haben.

```auto-apps-demo
at 91 M
at 100 LEFT
at 111 RIGHT
at 112 RIGHT
at 124 RIGHT
at 141 LEFT
at 150 LEFT
at 151 s
at 159 M
```

## 2:45 – Kino im Fahrzeug

Nun kommt eine echte zusätzliche Arbeitslast hinzu: Der Multimedia-Service
streamt ein ASCII-Video. Wir setzen zurück, die Kamera übernimmt die Anzeige.
Vorwärts kehrt das Video zurück. Bei FAST zeigt die Demo stattdessen ihren
Hinweis, dass Video nicht abgespielt werden soll. Die automatische Reaktion
auf die Motorbetriebsart bleibt Aufgabe der Services und des Clients.

```auto-apps-demo
at 165 V
at 169 ENTER
at 182 LEFT
at 193 RIGHT
at 194 RIGHT
at 206 RIGHT
at 219 LEFT
at 228 LEFT
at 229 s
at 235 V
```

## 4:03 – Die Systemperspektive

Wir öffnen den Controller. Falls nötig, wird die Demo hier für die
PIN-Eingabe angehalten. Nach erfolgreicher Anmeldung setzt D den Zeitplan
fort. Der Controller aggregiert die Gesundheitsinformationen und zeigt die
aktuellen Ressourcenlimits. Mit I wechseln wir zu den Timing-Diagnosen und
anschließend zur Diagnose des gemeinsam genutzten Mutex.

```auto-apps-demo
at 243 O
at 258 I
at 273 I
```

Wir können CPU-Affinität, CPU-Gewicht oder die synthetischen Budgets in der
PIN-geschützten Tuning-Ansicht ändern. Für eine ausführliche FFI-Demonstration
halten wir den Zeitplan mit D an und führen die vorbereiteten Experimente
manuell aus. Nach Abschluss muss der Controller für die nächste O-Aktion
weiterhin geöffnet sein. Getrennte CPU-Kerne helfen gegen CPU-Konkurrenz,
aber ein gemeinsam genutzter Mutex kann dennoch eine zeitliche Abhängigkeit
erzeugen. Freedom from Interference ist deshalb eine Eigenschaft, die wir
für die konkrete Architektur und ihre Anforderungen nachweisen müssen.

```auto-apps-demo
at 288 O
at 295 s
```

Das Radio darf uns bei einer schnellen Fahrt im Stich lassen. Der Antrieb
darf es nicht. Diese Demo ist kein Safety Case, sondern ein Experimentierfeld,
auf dem wir mögliche Interferenzmechanismen nachvollziehen können.
