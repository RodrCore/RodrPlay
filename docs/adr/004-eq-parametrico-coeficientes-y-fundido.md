# ADR-004: EQ paramétrico con coeficientes publicados sin bloqueos y fundido de 10 ms

- Estado: aceptada
- Fecha: 2026-12-21

## Contexto

La parte B de la Etapa 4 añade un ecualizador paramétrico a la cadena DSP del ADR-003. El usuario lo mueve desde la UI mientras suena la música, y eso plantea cuatro problemas: pasar los parámetros al hilo de audio sin bloqueos ni reservas, evitar chasquidos al encenderlo, apagarlo o moverlo, no perder el camino bit-perfect cuando el EQ no hace nada, y guardar los ajustes de forma que un archivo roto no deje la app sin arrancar.

## Decisión

- **Filtros:** biquads de las fórmulas del *Audio EQ Cookbook* (RBJ), forma transpuesta directa II, en `double`, con estado independiente por canal. Hasta 10 bandas (pico, shelf grave y agudo, paso bajo y alto) más preamplificador. La frecuencia se limita a [20 Hz, 0,45 × tasa] y la Q a [0,1, 20] para que el filtro siga siendo estable en cualquier tasa de salida.
- **Publicación de parámetros:** el hilo de control calcula los coeficientes para la tasa real de salida y los publica en un buffer triple (`TripleBuffer`, un productor y un consumidor, sin bloqueos ni reservas). El hilo de audio adquiere el último conjunto una vez por trozo.
- **Coeficientes alineados con la banda:** cada banda mantiene su posición (con coeficientes de identidad si está apagada o no hace nada). Compactar la lista movería el estado de los filtros restantes al encender una banda y produciría un chasquido.
- **Sin saltos:** los coeficientes se interpolan linealmente en 10 ms al mover un control (la región de estabilidad de un biquad es convexa: interpolar entre dos filtros estables da filtros estables). Al encender o apagar se mezclan en 10 ms la señal seca y la procesada. Al empezar una pista el estado de los filtros se pone a cero.
- **Inactivo es identidad:** un EQ apagado, o encendido con todo plano (picos y shelf a 0 dB), no está activo. La cadena no lo llama y la reproducción sigue siendo bit-perfect. Al terminar el fundido de apagado la etapa se queda inactiva y la salida es idéntica byte a byte a la fuente.
- **Margen automático:** por defecto el preamplificador baja lo que el EQ sube como máximo (pico de la respuesta de la cascada, evaluado en 2048 frecuencias), de modo que ninguna combinación recorta. Se puede desactivar. El nivel medio baja al subir bandas; se prefiere eso al recorte, que es distorsión.
- **Ajustes:** archivo de texto versionado (`rodrplay-eq 1`) en `core/storage`, sin dependencias nuevas. Se escribe a un archivo temporal y se renombra. Un archivo que existe pero no se entiende se aparta como `<ruta>.invalid` (sin sobrescribir uno anterior) y se arranca con el EQ por defecto: el usuario no pierde lo que había y la app arranca. Los números se leen y escriben con el locale clásico, porque `std::from_chars` de coma flotante no está en el libc++ del NDK r27.
- **UI:** en Android, 10 bandas de ganancia (±12 dB) con interruptor y restablecer. Frecuencia, Q y tipo se editan en el archivo. No hay UI de escritorio todavía; en Linux y Windows se prueba con `--eq archivo` en los programas de prueba.

## Consecuencias

- El hilo de audio no reserva memoria ni bloquea con el EQ activo y moviéndolo en caliente (prueba de reservas con mutación comprobada).
- Con el EQ apagado la salida no cambia ni un byte; con el EQ activo se paga conversión a `double`, 10 biquads por canal y dithering, medido en `docs/stages/stage-4.md`.
- La interpolación de coeficientes es lineal y no preserva exactamente la respuesta intermedia; en 10 ms es inaudible y evita saltos. Una banda que pasa de ninguna ganancia a mucha tiene un transitorio de 10 ms.
- Mientras la reproducción está en pausa, el fundido de apagado no avanza (no hay trozos que procesar): el estado seguirá diciendo "procesamiento de señal activo" hasta reanudar.
- El margen automático hace que subir una banda baje el volumen percibido en vez de recortar.

## Alternativas consideradas

- **Parámetros con mutex o copiar los ajustes bajo un candado:** viola la regla de tiempo real.
- **Intercambio de punteros con liberación diferida:** necesita un mecanismo de reclamación de memoria; el buffer triple de un tipo de copia trivial es más simple.
- **Fundido solo al apagar:** al encender, el estado de los filtros empieza en cero y el salto de la señal seca a la procesada sería audible.
- **Sin margen automático:** el usuario que sube graves y agudos a la vez recorta sin saberlo.
- **Filtros en `float`:** el ruido de redondeo de los biquads a frecuencias bajas es medible; `double` no cuesta casi nada (ADR-003).
