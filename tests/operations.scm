; Operations on tracks: normalize, mix and resample.

(use-modules ((srfi srfi-1) #:select (append-map)))

(define rate 8000)

(define (write-samples item samples)
  (let ((fd (sw-open (gpsm-swfile-filename item) O_RDWR)))
    (sw-write fd (list->f32vector samples))
    (sw-close fd)
    (gpsm-invalidate-swapfile (gpsm-swfile-filename item))))

(define (read-samples item)
  (let* ((fd (sw-open (gpsm-swfile-filename item) O_RDONLY))
	 (vec (sw-read-floatvec fd (gpsm-item-hsize item))))
    (sw-close fd)
    (f32vector->list vec)))

(define (new-track samples)
  (let ((track (gpsm-newswfile "track")))
    (gpsm-swfile-set-samplerate! track rate)
    (write-samples track samples)
    track))

; A group with the tracks below each other, each at its own start.
(define (new-group starts . tracks)
  (let ((grp (gpsm-newgrp "group")))
    (for-each (lambda (track start vpos)
		(gpsm-item-place grp track start vpos))
	      tracks starts (iota (length tracks)))
    grp))

(define (sine amplitude freq len)
  (map (lambda (i) (* amplitude (sin (/ (* 2 3.14159265 freq i) rate))))
       (iota len)))

(define (peak samples)
  (apply max (map abs samples)))

(define (near? a b)
  (< (abs (- a b)) 0.0002))

(define (same? a b)
  (and (= (length a) (length b))
       (not (memq #f (map near? a b)))))

(define (every-second samples)
  (if (null? samples)
      '()
      (cons (car samples) (every-second (cddr samples)))))

(define (scaled factor samples)
  (map (lambda (sample) (* factor sample)) samples))

; Compares the waves away from the ends, where the FFT plugins fade.
(define (same-middle? a b)
  (let ((middle (lambda (samples)
		  (list-head (list-tail samples 2000) 7000))))
    (same? (middle a) (middle b))))

; Whether the operation threw an error.
(define (error? op)
  (catch 'glame-error (lambda () (op) #f) (lambda args #t)))

(define frames 20000)
(define quiet (sine 0.1 100 frames))
(define quieter (sine 0.05 250 frames))


; Normalize

(define track (new-track quiet))
(define original (read-samples track))
(swtest "Normalize to a peak"
	(lambda ()
	  (list (gpsm-normalize track 0 frames 0.8)
		(same? (read-samples track) (scaled 8 quiet))))
	'(#t #t))
(swtest "Undo of normalize"
	(lambda ()
	  (gpsm-op-undo track)
	  (list (equal? (read-samples track) original)
		(gpsm-op-can-undo? track)))
	'(#t #f))

; The period of the sine is a whole number of samples.
(swtest "Normalize to an RMS value"
	(lambda ()
	  (gpsm-normalize track 0 frames 0.5 100)
	  (near? (peak (read-samples track)) (* 0.5 (sqrt 2))))
	#t)
(gpsm-op-undo track)

(swtest "Normalize silence"
	(lambda ()
	  (let ((silence (new-track (make-list 100 0.0))))
	    (list (gpsm-normalize silence 0 100 1.0)
		  (peak (read-samples silence)))))
	'(#t 0.0))

(swtest "Normalize to a wrong level"
	(lambda () (error? (lambda () (gpsm-normalize track 0 frames 0.0))))
	#t)

(swtest "Normalize a track that is linked twice"
	(lambda ()
	  (gpsm-normalize (new-group '(0 0) track (gpsm-swfile-link track))
			  0 frames 0.8)
	  (same? (read-samples track) (scaled 8 quiet)))
	#t)
(gpsm-op-undo-and-forget (gpsm-item-parent track))

; The parts of the file that the links have in the range add up to all of it.
(define (normalize-links start1 start2 from)
  (let* ((linked (new-track quiet))
	 (grp (new-group (list start1 start2) linked (gpsm-swfile-link linked))))
    (list (gpsm-normalize grp from frames 0.8)
	  (same? (read-samples linked) (scaled 8 quiet)))))
(swtest "Normalize a track that is linked at two places"
	(lambda ()
	  (list (normalize-links 0 frames 0)
		(normalize-links frames 0 0)
		(normalize-links 0 frames (/ frames 2))))
	'((#t #t) (#t #t) (#t #t)))

; Both tracks get the same factor. The range starts before the second track
; and ends behind the first one.
(define second (new-track quieter))
(define grp (new-group '(0 1000) track second))
(define (splice samples from factor)
  (append (list-head samples from) (scaled factor (list-tail samples from))))
(swtest "Normalize a range of a group"
	(lambda ()
	  (gpsm-normalize grp 500 (* 2 frames) 1.0)
	  (map same? (map read-samples (list track second))
	       (list (splice quiet 500 10) (scaled 10 quieter))))
	'(#t #t))
(swtest "Undo of a group in one step"
	(lambda ()
	  (gpsm-op-undo-and-forget grp)
	  (list (same? (read-samples track) quiet)
		(same? (read-samples second) quieter)
		(gpsm-op-can-undo? grp)))
	'(#t #t #f))

; Cancel after the first of the two tracks is scaled.
(define (cancel-late part)
  (< part 0.75))
(define (untouched? op)
  (let ((before (map read-samples (list track second))))
    (list (op)
	  (equal? before (map read-samples (list track second)))
	  (gpsm-op-can-undo? grp))))
(swtest "Cancel normalize"
	(lambda ()
	  (untouched?
	   (lambda () (gpsm-normalize grp 0 (* 2 frames) 1.0 0 cancel-late))))
	'(#f #t #f))
(swtest "Error in the progress procedure"
	(lambda ()
	  (untouched?
	   (lambda ()
	     (gpsm-normalize grp 0 (* 2 frames) 1.0 0
			     (lambda (part) (car part))))))
	'(#f #t #f))


; Mix

(define pi/2 1.5707963)
(define (sum samples1 samples2)
  (map + samples1 samples2))
(define (silence len)
  (make-list len 0.0))
(define (mix-samples . args)
  (map read-samples (reverse (gpsm-grp-items (apply gpsm-mix args)))))

(define pair (new-group '(0 0) (new-track quiet) (new-track quieter)))
(swtest "Mix two tracks to their sum"
	(lambda ()
	  (let ((mix (gpsm-mix pair 0 frames 'mono)))
	    (list (map (lambda (track)
			 (list (gpsm-swfile-samplerate track)
			       (same? (read-samples track)
				      (sum quiet quieter))))
		       (gpsm-grp-items mix))
		  (gpsm-item-label mix)
		  (equal? (gpsm-item-parent mix) (gpsm-root)))))
	(list (list (list rate #t)) "Mixed: group" #t))

; Each of these letters takes two bytes.
(define long-name (string-append "x" (make-string 200 #\xe9)))
(swtest "Mix a group with a long name"
	(lambda ()
	  (let ((group (new-group '(0) (new-track quiet))))
	    (gpsm-item-set-label! group long-name)
	    (gpsm-item-label (gpsm-mix group 0 frames 'mono))))
	(string-append "Mixed: " long-name))

; One track moves to the left and gets quieter, the other one to the right.
(swtest "Mix to stereo with gain and position"
	(lambda ()
	  (map same?
	       (mix-samples pair 0 frames 'stereo
			    (list (list -20 (- pi/2)) (list 0 pi/2)))
	       (list (scaled 0.1 quiet) quieter)))
	'(#t #t))

; The second track of grp starts at 1000.
(swtest "Mix a range of tracks that start apart"
	(lambda ()
	  (map same?
	       (mix-samples grp 500 2000 'mono)
	       (list (sum (list-head (list-tail quiet 500) 2000)
			  (append (silence 500) (list-head quieter 1500))))))
	'(#t))

(swtest "Mix with a wrong number of channels"
	(lambda ()
	  (error? (lambda () (gpsm-mix pair 0 frames 'mono '((0 0))))))
	#t)
(swtest "Mix different samplerates"
	(lambda ()
	  (gpsm-swfile-set-samplerate! second 44100)
	  (let ((result (error? (lambda () (gpsm-mix grp 0 frames 'mono)))))
	    (gpsm-swfile-set-samplerate! second rate)
	    result))
	#t)

(define (count-swapfiles)
  (let ((dir (sw-opendir)))
    (let loop ((count 0))
      (if (= (sw-readdir dir) -1)
	  (begin
	    (sw-closedir dir)
	    count)
	  (loop (+ count 1))))))
(swtest "Cancel mix"
	(lambda ()
	  (let ((items (length (gpsm-grp-items (gpsm-root))))
		(files (count-swapfiles)))
	    (append (untouched?
		     (lambda ()
		       (gpsm-mix grp 0 frames 'stereo '() (lambda (part) #f))))
		    (list (- (length (gpsm-grp-items (gpsm-root))) items)
			  (- (count-swapfiles) files)))))
	'(#f #t #f 0 0))

; The first call comes before the network starts, the second one while it runs.
(define (cancel-running)
  (let ((calls 0))
    (lambda (part)
      (set! calls (+ calls 1))
      (< calls 2))))
(swtest "Cancel a running mix"
	(lambda ()
	  (let* ((long (gpsm-newswfile "long"))
		 (len 5000000)
		 (fd (sw-open (gpsm-swfile-filename long) O_RDWR)))
	    (sw-ftruncate fd (* SAMPLE_SIZE len))
	    (sw-close fd)
	    (gpsm-invalidate-swapfile (gpsm-swfile-filename long))
	    (gpsm-mix long 0 len 'mono '() (cancel-running))))
	#f)

(define (plugin? name)
  (not (error? (lambda () (plugin-get name)))))

(if (plugin? "triplePara")
    (swtest "Mix with the equalizer"
	    (lambda ()
	      (define (mix-peak . bands)
		(peak (car (mix-samples (new-group '(0) (new-track quiet))
					0 frames 'mono
					(list (append '(0 0) bands))))))
	      ; A band without gain may have any frequency, but one with gain
	      ; must stay below half the samplerate.
	      (list (< 0.198 (mix-peak '(100 6) '(1000 0) '(8000 0)) 0.202)
		    (< 0.099 (mix-peak '(100 0) '(1000 0) '(3000 6)) 0.101)
		    (error? (lambda () (mix-peak '(100 6) '(1000 0) '(3999 6))))
		    (error? (lambda () (mix-peak '(100 6) '(1000 0) '(8000 6))))))
	    '(#t #t #t #t))
    (swtest "Mix without the equalizer plugin"
	    (lambda ()
	      (error? (lambda ()
			(gpsm-mix pair 0 frames 'mono
				  '((0 0 (100 6)) (0 0))))))
	    #t))


; FFT

; After fft come nodes for the plugins, a name and parameters each.
(define (through-fft samples blocksize oversamp . plugins)
  (let ((net (net-new))
	(in (new-track samples))
	(out (new-track '())))
    (nodes-connect
     (map (lambda (node) (apply net-add-node net node))
	  `(("swapfile-in" ("filename" ,(gpsm-swfile-filename in)))
	    ("fft" ("blocksize" ,blocksize) ("oversamp" ,oversamp))
	    ,@plugins
	    ("swapfile-out" ("filename" ,(gpsm-swfile-filename out))))))
    (net-run net)
    (gpsm-invalidate-swapfile (gpsm-swfile-filename out))
    (read-samples out)))

; The largest error away from the ends, after resampling from 44100 to 48000 Hz.
; Blocks get out-size samples.
(define (resample-error blocksize oversamp out-size)
  (let ((middle (lambda (samples) (list-head (list-tail samples 3000) 15000))))
    (peak (map -
	       (middle (through-fft quiet blocksize oversamp
				    '("fft_resample" ("frequency" 48000))
				    '("ifft")))
	       (middle (sine 0.1 (/ (* 100 blocksize) out-size) frames))))))

(if (plugin? "fft")
    (begin
      (swtest "Transform a sine and back"
	      (lambda ()
		(map (lambda (blocksize oversamp)
		       (same-middle? (through-fft quiet blocksize oversamp
						  '("ifft"))
				     quiet))
		     '(512 512 500 512 2048)
		     '(1 2 3 4 8)))
	      (make-list 5 #t))
      ; With this block size, a write past the end also breaks the heap without
      ; AddressSanitizer.
      (swtest "Equalize without a change"
	      (lambda ()
		(same-middle? (through-fft quiet 510 2
					   '("fft_equalizer") '("ifft"))
			      quiet))
	      #t)
      (swtest "Bandpass from 0 Hz and below"
	      (lambda ()
		(map (lambda (minimum)
		       (same-middle? (through-fft quiet 510 2
						  `("fft_bandpass"
						    ("band minimum" ,minimum))
						  '("ifft"))
				     quiet))
		     '(0 -1000)))
	      '(#t #t))
      ; The network runs at 44100 Hz.
      (swtest "Bandpass is silent outside its band"
	      (lambda ()
		(define (band-peak freq)
		  (peak (list-head
			 (list-tail
			  (through-fft (sine 0.1 (/ (* freq rate) 44100) frames)
				       2048 8
				       '("fft_bandpass" ("band minimum" 1000)
							("band maximum" 2000))
				       '("ifft"))
			  3000)
			 10000)))
		(list (map (lambda (freq) (< (band-peak freq) 0.0001))
			   '(100 500 750 850 2150 4000 20000))
		      (map (lambda (freq) (< 0.099 (band-peak freq) 0.101))
			   '(1150 1500 1850))))
	      '((#t #t #t #t #t #t #t) (#t #t #t)))
      ; Without a drift, the blocks stay a whole number of samples apart here.
      (swtest "Resample a sine in a network"
	      (lambda ()
		(map (lambda (blocksize oversamp out-size limit)
		       (< (resample-error blocksize oversamp out-size) limit))
		     '(2048 512)
		     '(1 2)
		     '(2230 558)
		     '(0.02 0.0002)))
	      (make-list 2 #t))
      ; The blocks hardly overlap here. NaN samples make the peak NaN.
      (swtest "Keep the level with a low drift"
	      (lambda ()
		(append-map
		 (lambda (blocksize)
		   (map (lambda (drift)
			  (< 0.09
			     (peak (through-fft quiet blocksize 2
						'("fft_resample"
						  ("frequency" 4000))
						`("ifft" ("drift" ,drift))))
			     0.15))
			'(0.5 0.5005)))
		 '(512 513 2048)))
	      (make-list 6 #t))))


; Resample

(define (rates)
  (map gpsm-swfile-samplerate (list track second)))
(define half (/ rate 2))

; Returns whether level, length and frequency are right after a resample
; from 44100 Hz. The output fades out within the last 300 samples.
(define (resample-sine new-rate freq)
  (let ((track (new-track (map (lambda (i)
				 (* 0.1 (sin (/ (* 2 3.14159265 freq i)
						44100))))
			       (iota 441000)))))
    (gpsm-swfile-set-samplerate! track 44100)
    (gpsm-resample track new-rate)
    (let* ((samples (list->f32vector (read-samples track)))
	   (len (f32vector-length samples))
	   (end (- len 2000)))
      (list (< 0.99 (/ (rms samples 2000 end) (/ 0.1 (sqrt 2))) 1.01)
	    (= len (* 10 new-rate))
	    (< 0.05 (rms samples (- len 400) (- len 300)))
	    (< (abs (- (* new-rate (sine-freq samples 2000 end)) freq))
	       0.01)))))
(define (rms samples from to)
  (let loop ((i from) (sum 0.0))
    (if (< i to)
	(loop (+ i 1) (+ sum (expt (f32vector-ref samples i) 2)))
	(sqrt (/ sum (- to from))))))
; Periods for each sample, from the first to the last upward crossing.
(define (sine-freq samples from to)
  (let loop ((i from) (first #f) (last #f) (periods -1))
    (if (< i to)
	(let ((a (f32vector-ref samples i))
	      (b (f32vector-ref samples (+ i 1))))
	  (if (and (< a 0) (>= b 0))
	      (let ((crossing (+ i (/ a (- a b)))))
		(loop (+ i 1) (or first crossing) crossing (+ periods 1)))
	      (loop (+ i 1) first last periods)))
	(/ periods (- last first)))))

; Global, because the garbage collector deletes networks without references.
(define drift-net (net-new))

(if (plugin? "Resample")
    (begin
      (swtest "Resample to half the rate"
	      (lambda ()
		(let* ((result (gpsm-resample grp half))
		       (samples (read-samples track)))
		  (list result
			(map gpsm-item-hsize (list track second))
			(rates)
			(same-middle? samples (every-second quiet)))))
	      (list #t (list (/ frames 2) (/ frames 2)) (list half half) #t))
      (swtest "Undo of resample"
	      (lambda ()
		(gpsm-op-undo grp)
		(list (same? (read-samples track) quiet)
		      (same? (read-samples second) quieter)
		      (rates)
		      (gpsm-op-can-undo? grp)))
	      (list #t #t (list rate rate) #f))
      (swtest "Redo of resample, and undo again"
	      (lambda ()
		(gpsm-op-redo grp)
		(let ((redone (list (map gpsm-item-hsize (list track second))
				    (rates)
				    (same-middle? (read-samples track)
						  (every-second quiet)))))
		  (gpsm-op-undo grp)
		  (append redone
			  (list (same? (read-samples track) quiet)
				(rates)))))
	      (list (list (/ frames 2) (/ frames 2)) (list half half) #t
		    #t (list rate rate)))
      ; Links to the same file with different samplerates. One of them may have
      ; the new one already.
      (swtest "Resample a track that is linked at two places"
	      (lambda ()
		(define (resample-links rate1 rate2)
		  (let* ((linked (new-track quiet))
			 (link (gpsm-swfile-link linked))
			 (grp (new-group (list 0 frames) linked link)))
		    (gpsm-swfile-set-samplerate! linked rate1)
		    (gpsm-swfile-set-samplerate! link rate2)
		    (list (gpsm-resample grp half)
			  (gpsm-item-hsize linked)
			  (gpsm-item-hsize link)
			  (gpsm-swfile-samplerate linked)
			  (gpsm-swfile-samplerate link))))
		(list (resample-links rate rate)
		      (resample-links rate half)
		      (resample-links half rate)))
	      (make-list 3 (list #t (/ frames 2) (/ frames 2) half half)))
      ; Undo gives each link its own samplerate again, in any order, also one
      ; outside the resampled item.
      (swtest "Undo of resample with different samplerates of links"
	      (lambda ()
		(define (undo-links rate1 rate2 new-rate get-item)
		  (let* ((linked (new-track quiet))
			 (link (gpsm-swfile-link linked))
			 (grp (new-group (list 0 frames) linked link))
			 (item (get-item grp link))
			 (get-rates (lambda ()
				      (map gpsm-swfile-samplerate
					   (list linked link)))))
		    (gpsm-swfile-set-samplerate! linked rate1)
		    (gpsm-swfile-set-samplerate! link rate2)
		    (gpsm-resample item new-rate)
		    (gpsm-op-undo item)
		    (let ((undone (get-rates)))
		      (gpsm-op-redo item)
		      (let ((redone (get-rates)))
			(gpsm-op-undo item)
			(list undone redone (get-rates)
			      (same? (read-samples linked) quiet))))))
		(define (group grp link) grp)
		(define (only-link grp link) link)
		(list (undo-links rate half rate only-link)
		      (undo-links rate half half group)
		      (undo-links half rate half group)))
	      (list (list (list rate half) (list rate rate) (list rate half) #t)
		    (list (list rate half) (list half half) (list rate half) #t)
		    (list (list half rate) (list half half) (list half rate)
			  #t)))
      (swtest "Resample an empty track"
	      (lambda ()
		(let ((empty (gpsm-newswfile "empty")))
		  (gpsm-swfile-set-samplerate! empty rate)
		  (list (gpsm-resample empty half)
			(gpsm-item-hsize empty)
			(gpsm-swfile-samplerate empty))))
	      (list #t 0 half))
      (swtest "Resample an empty track next to a full one"
	      (lambda ()
		(let ((empty (gpsm-newswfile "empty"))
		      (full (new-track quiet)))
		  (gpsm-swfile-set-samplerate! empty rate)
		  (list (gpsm-resample (new-group '(0 0) empty full) half)
			(map gpsm-item-hsize (list empty full))
			(map gpsm-swfile-samplerate (list empty full)))))
	      (list #t (list 0 (/ frames 2)) (list half half)))
      (swtest "Resample a sine"
	      (lambda ()
		(map resample-sine
		     '(22050 48000 88200 48000 5000)
		     '(440 440 440 8000 440)))
	      (make-list 5 '(#t #t #t #t)))
      (swtest "Refuse a drift below 0.5"
	      (lambda ()
		(let ((ifft (net-add-node drift-net "ifft")))
		  (error? (lambda () (node-set-params ifft '("drift" 0.49))))))
	      #t)
      (swtest "Cancel resample"
	      (lambda ()
		(append (untouched?
			 (lambda ()
			   (gpsm-resample grp half (lambda (part) (< part 0.5)))))
			(rates)))
	      (list #f #t #f rate rate)))
    (swtest "Resample without FFTW"
	    (lambda ()
	      (append (untouched?
		       (lambda () (error? (lambda () (gpsm-resample grp half)))))
		      (rates)))
	    (list #t #t #f rate rate)))
