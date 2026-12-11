# Auto Apps – Wenn das Radio dem Motor in die Quere kommt

Live-Demo, etwa fünf Minuten reine Timeline (plus manuelle PIN-Pausen).
Die Zeitmarken sind Sekunden ab F6. Die Blöcke `auto-apps-demo` enthalten
alle ausführbaren Aktionen, der übrige Markdown-Text ist Vortragsmanuskript.
Die Datei `presentation.demo` enthält dieselben Aktionen ohne Sprechertext.

**Vorbereitung:** frisch gestarteter Client, Radio eingeschaltet, PARK,
Monitor/Video/Controller geschlossen, mindestens 100×31 Terminalzeichen.
Engine, Sensors, Multimedia und Controller müssen verfügbar sein. Keine
Änderung der Tuning-Parameter in diesem Beispiel. Für sichtbare CPU-Interferenz
vorher ein erprobtes gemeinsames CPU-Profil einstellen; bei getrennten CPUs
sind keine bestimmten Overruns zu erwarten. Mindestens eine abspielbare
Animation muss im serverseitigen Katalog verfügbar sein. Bei PIN-Abfragen
manuell authentifizieren und F6 drücken; der Zeitplan ist dann eingefroren.

## 0:00 – Einsteigen und losfahren

Stellen wir uns vor, wir steigen in ein modernes softwaredefiniertes Fahrzeug.
Wir haben auf der einen Seite den Antrieb, die Sensoren und Funktionen, deren
zeitlich korrektes Verhalten für die Sicherheit wichtig ist. Auf der anderen
Seite laufen Radio und Video. Und alle teilen sich dieselbe High Performance
Compute Platform. Die Auto Apps Demo auf AutoSD 10 macht diese Architektur
sichtbar. Wir schalten das Radio ein, wechseln den Sender und drehen auf.

```auto-apps-demo
at 0 0
at 5 SPACE
at 9 +
```

Sobald wir zurücksetzen, wird die Lautstärke automatisch reduziert. Das ist
kein Tastaturtrick des Clients: Der Motor meldet seine tatsächlich eingestellte
Betriebsart über SOME/IP, und der Multimedia-Service reagiert darauf.

```auto-apps-demo
at 18 1
at 30 2
```

Jetzt fahren wir langsam vorwärts. Der Engine-Worker braucht dabei nur die
Hälfte seines CPU-Spitzenbudgets. Bei hoher Geschwindigkeit verdoppeln wir den
synthetischen Rechenbedarf. Falls sich Radio und Motor einen CPU-Kern teilen,
können die Daten im Radio sichtbar gestört werden. Ein Container allein stellt
keine zeitliche Isolation her.

```auto-apps-demo
at 44 3
at 63 2
at 75 4
at 81 0
```

Die Fahrt ist beendet. Wir sind wieder im Parkmodus. Der Motor führt auch im
Stand seine synthetischen periodischen Jobs aus. Das ist unser Testaufbau,
kein Modell des realen Energieverbrauchs eines Motors.

## 1:31 – Unter die Motorhaube schauen

Der Monitor macht aus dem sichtbaren Effekt eine messbare Beobachtung.
Wir sehen Status, CPU-Anteil, RAM und Overrun-Ereignisse der drei Services.
Im Rückwärtsgang kommt diesmal die simulierte Kamera hinzu. Der Client
zeigt sie nur, wenn Monitor oder Video geöffnet sind. Sensorzustand und
Rückfahrinformation kommen aus der Root-Domäne.

```auto-apps-demo
at 91 M
at 100 1
at 112 2
at 124 3
at 141 2
at 151 0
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
at 182 1
at 194 2
at 206 3
at 219 2
at 229 0
at 235 V
```

## 4:03 – Die Systemperspektive

Wir öffnen den Controller. Falls nötig, wird die Demo hier für die
PIN-Eingabe angehalten. Nach erfolgreicher Anmeldung setzt F6 den Zeitplan
fort. Der Controller aggregiert die Gesundheitsinformationen und zeigt die
aktuellen Ressourcenlimits. Mit D wechseln wir zu den Timing-Diagnosen und
anschließend zur Diagnose des gemeinsam genutzten Mutex.

```auto-apps-demo
at 243 C
at 258 D
at 273 D
```

Wir können CPU-Affinität, CPU-Gewicht oder die synthetischen Budgets in der
PIN-geschützten Tuning-Ansicht ändern. Für eine ausführliche FFI-Demonstration
halten wir den Zeitplan mit F6 an und führen die vorbereiteten Experimente
manuell aus. Nach Abschluss muss der Controller für die nächste C-Aktion
weiterhin geöffnet sein. Getrennte CPU-Kerne helfen gegen CPU-Konkurrenz,
aber ein gemeinsam genutzter Mutex kann dennoch eine zeitliche Abhängigkeit
erzeugen. Freedom from Interference ist deshalb eine Eigenschaft, die wir
für die konkrete Architektur und ihre Anforderungen nachweisen müssen.

```auto-apps-demo
at 288 C
at 295 0
```

Das Radio darf uns bei einer schnellen Fahrt im Stich lassen. Der Antrieb
darf es nicht. Diese Demo ist kein Safety Case, sondern ein Experimentierfeld,
auf dem wir mögliche Interferenzmechanismen nachvollziehen können.
