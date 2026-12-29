; WAV import, and export to WAV and Ogg Vorbis with save-eff.

(use-modules (rnrs bytevectors) (ice-9 binary-ports) (ice-9 iconv))

(define rate 8000)
(define frames 5000)
(define left (map (lambda (i) (- (* 12 i) 30000)) (iota frames)))
(define right (map (lambda (i) (* 100 (modulo i 300))) (iota frames)))

(define (read-bytes fname)
  (call-with-input-file fname get-bytevector-all #:binary #t))

; Write a 16 bit stereo WAV file.
(define (write-wav fname left right)
  (define size (* 4 (length left)))
  (call-with-output-file fname
    (lambda (port)
      (define (put-text text)
	(put-bytevector port (string->utf8 text)))
      (define (put-ints width . values)
	(put-bytevector port (sint-list->bytevector
			      values (endianness little) width)))
      (put-text "RIFF")
      (put-ints 4 (+ 36 size))
      (put-text "WAVEfmt ")
      (put-ints 4 16)
      (put-ints 2 1 2)
      (put-ints 4 rate (* 4 rate))
      (put-ints 2 4 16)
      (put-text "data")
      (put-ints 4 size)
      (for-each (lambda (l r) (put-ints 2 l r)) left right))
    #:binary #t))

; libaudiofile and the built-in reader scale samples differently, by 1/32768
; and 1/32767, so allow for the difference.
(define (same-samples? a b)
  (and (= (length a) (length b))
       (not (memq #f (map (lambda (x y) (<= (abs (- x y)) 1.01)) a b)))))

(define (imported-samples item)
  (let* ((fd (sw-open (gpsm-swfile-filename item) O_RDONLY))
	 (vec (sw-read-floatvec fd (gpsm-item-hsize item))))
    (sw-close fd)
    (map (lambda (sample) (* 32767 sample)) (f32vector->list vec))))

; Rate, position and whether the samples are right, for each track in order.
(define (import-tracks fname)
  (map (lambda (item expected)
	 (list (gpsm-swfile-samplerate item)
	       (if (< (gpsm-swfile-position item) 0) 'left 'right)
	       (same-samples? (imported-samples item) expected)))
       (sort (gpsm-grp-items (gpsm-import fname))
	     (lambda (a b)
	       (< (gpsm-item-vposition a) (gpsm-item-vposition b))))
       (list left right)))

(define tracks (list (list rate 'left #t) (list rate 'right #t)))

(write-wav "in.wav" left right)
(swtest "WAV import" (lambda () (import-tracks "in.wav")) tracks)

(save-eff "in.wav" "out.wav" '("null"))
(swtest "Export to WAV" (lambda () (import-tracks "out.wav")) tracks)

; The bytes of the data chunk.
(define (wav-data fname)
  (let* ((bytes (read-bytes fname))
	 (text (bytevector->string bytes "ISO-8859-1"))
	 (chunk (string-contains text "data"))
	 (size (bytevector-u32-ref bytes (+ chunk 4) (endianness little)))
	 (data (make-bytevector size)))
    (bytevector-copy! bytes (+ chunk 8) data 0 size)
    data))

; Every 16 bit value, on both channels.
(define all-values (iota 65536 -32768))
(write-wav "all.wav" all-values (reverse all-values))
(save-eff "all.wav" "all-out.wav" '("null"))
(swtest "Same samples from WAV to WAV"
	(lambda () (equal? (wav-data "all.wav") (wav-data "all-out.wav"))) #t)

(define (last-match text pattern)
  (let loop ((pos (string-contains text pattern)))
    (let ((next (string-contains text pattern (+ pos 1))))
      (if next (loop next) pos))))

; The last page of an Ogg stream: at byte 5 the flags, where 4 marks the end of
; the stream, and at byte 6 the number of frames so far.
(define (last-ogg-page fname)
  (let* ((bytes (read-bytes fname))
	 (text (bytevector->string bytes "ISO-8859-1"))
	 (page (last-match text "OggS")))
    (list (string-prefix? "OggS" text)
	  (logand 4 (bytevector-u8-ref bytes (+ page 5)))
	  (bytevector-u64-ref bytes (+ page 6) (endianness little)))))

; meson.build expects this test only if the plugin was built.
(if (plugin-get "write_oggvorbis_file")
    (begin
      (set! write-file "write_oggvorbis_file")
      (save-eff "in.wav" "out.ogg" '("null"))
      (swtest "Export to Ogg Vorbis"
	      (lambda () (last-ogg-page "out.ogg")) (list #t 4 frames))
      (set! write-file "write-file")
      (save-eff "in.wav" "auto.OGG" '("null"))
      (swtest "Ogg Vorbis chosen by write-file"
	      (lambda () (last-ogg-page "auto.OGG")) (list #t 4 frames))))
(if (false-if-exception (plugin-get "write_mp3_file"))
    (begin
      (save-eff "in.wav" "auto.mp3" '("null"))
      (swtest "MP3 chosen by write-file"
	      (lambda () (bytevector-u8-ref (read-bytes "auto.mp3") 0)) 255)))
