; Samples and raw bytes written to and read back from the swapfile.

(define (round-trip data read)
  (let ((fd (sw-creat 999)))
    (sw-write fd data)
    (sw-lseek fd 0 SEEK_SET)
    (let ((result (read fd)))
      (sw-close fd)
      (sw-unlink 999)
      result)))

(define samples '(0.0 0.5 -0.25 1.0 -1.0 0.0009765625))
(define (read-samples fd)
  (sw-read-floatvec fd (length samples)))

(swtest "Sample vector"
	(lambda () (round-trip (list->vector samples) read-samples))
	(list->f32vector samples))
(swtest "Uniform sample vector"
	(lambda () (round-trip (list->f32vector samples) read-samples))
	(list->f32vector samples))

; sw-read-string stops at a zero byte.
(define bytes
  (list->string (map (lambda (i) (integer->char (+ i 1))) (iota 255))))
(swtest "Raw bytes"
	(lambda () (round-trip bytes (lambda (fd) (sw-read-string fd 255))))
	bytes)
