/*
 *  Squeezelite - lightweight headless squeezebox emulator
 *
 *  (c) Adrian Smith 2012-2015, triode1@btinternet.com
 *      Ralph Irving 2015-2026, ralph_irving@hotmail.com
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// Common output function

#include "squeezelite.h"

static log_level loglevel;

struct outputstate output;

static struct buffer buf;

struct buffer *outputbuf = &buf;

u8_t *silencebuf;
#if DSD
u8_t *silencebuf_dsd;
#endif

bool user_rates = false;
unsigned hdmi_delay = 750;

#define LOCK   mutex_lock(outputbuf->mutex)
#define UNLOCK mutex_unlock(outputbuf->mutex)

// functions starting _* are called with mutex locked

frames_t _output_frames(frames_t avail) {

	frames_t frames, size;
	bool silence;
	u8_t flags = output.channels;
	unsigned frame_bytes = output_frame_bytes(output.out_channels, output.is_bitstream);

	s32_t cross_gain_in = 0, cross_gain_out = 0; s32_t *cross_ptr = NULL;

	s32_t gainL = output.current_replay_gain ? gain(output.gainL, output.current_replay_gain) : output.gainL;
	s32_t gainR = output.current_replay_gain ? gain(output.gainR, output.current_replay_gain) : output.gainR;

	if (output.invert) { gainL = -gainL; gainR = -gainR; }

	frames = _buf_used(outputbuf) / frame_bytes;
	silence = false;

	// start when threshold met
	if (output.state == OUTPUT_BUFFER && frames > output.threshold * output.next_sample_rate / 10 && frames > output.start_frames) {
		output.state = OUTPUT_RUNNING;
		LOG_INFO("start buffer frames: %u", frames);
		wake_controller();
	}

	// skip ahead - consume outputbuf but play nothing
	if (output.state == OUTPUT_SKIP_FRAMES) {
		if (frames > 0) {
			frames_t skip = min(frames, output.skip_frames);
			LOG_INFO("skip %u of %u frames", skip, output.skip_frames);
			frames -= skip;
			output.frames_played += skip;
			while (skip > 0) {
				frames_t cont_frames = min(skip, _buf_cont_read(outputbuf) / frame_bytes);
				skip -= cont_frames;
				_buf_inc_readp(outputbuf, cont_frames * frame_bytes);
			}
		}
		output.state = OUTPUT_RUNNING;
	}

	// pause frames - play silence for required frames
	if (output.state == OUTPUT_PAUSE_FRAMES) {
		LOG_INFO("pause %u frames", output.pause_frames);
		if (output.pause_frames == 0) {
			output.state = OUTPUT_RUNNING;
		} else {
			silence = true;
			frames = min(avail, output.pause_frames);
			frames = min(frames, MAX_SILENCE_FRAMES);
			output.pause_frames -= frames;
		}
	}

	// start at - play silence until jiffies reached
	if (output.state == OUTPUT_START_AT) {
		u32_t now = gettime_ms();
		if (now >= output.start_at || output.start_at > now + 10000) {
			output.state = OUTPUT_RUNNING;
		} else {
			u32_t delta_frames = (output.start_at - now) * output.current_sample_rate / 1000;
			silence = true;
			frames = min(avail, delta_frames);
			frames = min(frames, MAX_SILENCE_FRAMES);
		}
	}

	// play silence if buffering or no frames
	if (output.state <= OUTPUT_BUFFER || frames == 0) {
		silence = true;
		frames = min(avail, MAX_SILENCE_FRAMES);
	}

	LOG_SDEBUG("avail: %d frames: %d silence: %d", avail, frames, silence);
	frames = min(frames, avail);
	size = frames;

	while (size > 0) {
		frames_t out_frames;
		frames_t cont_frames = _buf_cont_read(outputbuf) / frame_bytes;
		int wrote;

		if (output.track_start && !silence) {
			if (output.track_start == outputbuf->readp) {
				unsigned delay = 0;
				bool hdmi_fmt_change = (output.out_channels != output.next_channels ||
				                        output.is_bitstream != output.next_is_bitstream ||
				                        output.bitstream_format != output.next_bitstream_format);
				if (hdmi_fmt_change) {
					delay = hdmi_delay;
#if PULSEAUDIO
					set_sample_rate(output.next_sample_rate);
#endif
				} else if (output.current_sample_rate != output.next_sample_rate) {
					delay = output.rate_delay;
#if PULSEAUDIO
					set_sample_rate(output.next_sample_rate);
#endif
				}
				IF_DSD(
				   if (output.outfmt != output.next_fmt) {
					   delay = output.dsd_delay;
				   }
				)
				if (delay) frames -= size;
				// add silence delay before/after track start on rate/dop change, or full post-switch silence on HDMI channel/bitstream change
				if (delay) {
					output.state = OUTPUT_PAUSE_FRAMES;
					if (hdmi_fmt_change) {
						output.pause_frames = output.next_sample_rate * delay / 1000;
						output.delay_active = false;
					} else if (!output.delay_active) {
						output.pause_frames = output.current_sample_rate * delay / 2000;
						output.delay_active = true;  // first delay - don't process track start
						break;
					} else {
						output.pause_frames = output.next_sample_rate * delay / 2000;
						output.delay_active = false; // second delay - process track start
					}
				}
				LOG_INFO("track start sample rate: %u channels: %u bitstream: %d replay_gain: %u", output.next_sample_rate, output.next_channels, output.next_is_bitstream, output.next_replay_gain);
				output.frames_played = 0;
				output.track_started = true;
				output.track_start_time = gettime_ms();
				output.current_sample_rate = output.next_sample_rate;
				output.out_channels = output.next_channels;
				output.is_bitstream = output.next_is_bitstream;
				output.bitstream_format = output.next_bitstream_format;
				frame_bytes = output_frame_bytes(output.out_channels, output.is_bitstream);
				IF_DSD(
				   output.outfmt = output.next_fmt;
				)
				if (output.is_bitstream) {
					output.current_replay_gain = FIXED_ONE;
				} else if (output.fade == FADE_INACTIVE || output.fade_mode != FADE_CROSSFADE) {
					output.current_replay_gain = output.next_replay_gain;
				}
				output.track_start = NULL;
				if (delay) break;
				continue;
			} else if (output.track_start > outputbuf->readp) {
				// reduce cont_frames so we find the next track start at beginning of next chunk
				frames_t to_start = (output.track_start - outputbuf->readp) / frame_bytes;
				if (to_start > 0) {
					cont_frames = min(cont_frames, to_start);
				} else {
					// output.track_start is misaligned within the current frame; align readp to track_start
					outputbuf->readp = output.track_start;
					continue;
				}
			}
		}

		IF_DSD(
			if (output.outfmt != PCM) {
				gainL = gainR = FIXED_ONE;
			}
		)

		if (output.is_bitstream) {
			unsigned ch;
			gainL = gainR = FIXED_ONE;
			flags = 0;
			output.fade = FADE_INACTIVE;
			for (ch = 0; ch < MAX_CHANNELS; ++ch) {
				output.gain[ch] = FIXED_ONE;
			}
		}

		if (output.fade && !silence) {
			if (output.fade == FADE_DUE) {
				if (output.fade_start == outputbuf->readp) {
					LOG_INFO("fade start reached");
					output.fade = FADE_ACTIVE;
				} else if (output.fade_start > outputbuf->readp) {
					cont_frames = min(cont_frames, (output.fade_start - outputbuf->readp) / frame_bytes);
				}
			}
			if (output.fade == FADE_ACTIVE) {
				// find position within fade
				frames_t cur_f = outputbuf->readp >= output.fade_start ? (outputbuf->readp - output.fade_start) / frame_bytes :
					(outputbuf->readp + outputbuf->size - output.fade_start) / frame_bytes;
				frames_t dur_f = output.fade_end >= output.fade_start ? (output.fade_end - output.fade_start) / frame_bytes :
					(output.fade_end + outputbuf->size - output.fade_start) / frame_bytes;
				if (cur_f >= dur_f) {
					if (output.fade_mode == FADE_INOUT && output.fade_dir == FADE_DOWN) {
						LOG_INFO("fade down complete, starting fade up");
						output.fade_dir = FADE_UP;
						output.fade_start = outputbuf->readp;
						output.fade_end = outputbuf->readp + dur_f * frame_bytes;
						if (output.fade_end >= outputbuf->wrap) {
							output.fade_end -= outputbuf->size;
						}
						cur_f = 0;
					} else if (output.fade_mode == FADE_CROSSFADE) {
						LOG_INFO("crossfade complete");
						if (_buf_used(outputbuf) >= dur_f * frame_bytes) {
							_buf_inc_readp(outputbuf, dur_f * frame_bytes);
							LOG_INFO("skipped crossfaded start");
						} else {
							LOG_WARN("unable to skip crossfaded start");
						}
						output.fade = FADE_INACTIVE;
						output.current_replay_gain = output.next_replay_gain;
					} else {
						LOG_INFO("fade complete");
						output.fade = FADE_INACTIVE;
					}
				}
				// if fade in progress set fade gain, ensure cont_frames reduced so we get to end of fade at start of chunk
				if (output.fade) {
					if (output.fade_end > outputbuf->readp) {
						cont_frames = min(cont_frames, (output.fade_end - outputbuf->readp) / frame_bytes);
					}
					if (output.fade_dir == FADE_UP || output.fade_dir == FADE_DOWN) {
						// fade in, in-out, out handled via altering standard gain
						s32_t fade_gain;
						if (output.fade_dir == FADE_DOWN) {
							cur_f = dur_f - cur_f;
						}
						fade_gain = to_gain((float)cur_f / (float)dur_f);
						gainL = gain(gainL, fade_gain);
						gainR = gain(gainR, fade_gain);
						if (output.invert) { gainL = -gainL; gainR = -gainR; }
					}
					if (output.fade_dir == FADE_CROSS) {
						// cross fade requires special treatment - performed later based on these values
						// support different replay gain for old and new track by retaining old value until crossfade completes
						if (output.out_channels == 2 && _buf_used(outputbuf) / frame_bytes > dur_f + size) {
							cross_gain_in  = to_gain((float)cur_f / (float)dur_f);
							cross_gain_out = FIXED_ONE - cross_gain_in;
							if (output.current_replay_gain) {
								cross_gain_out = gain(cross_gain_out, output.current_replay_gain);
							}
							if (output.next_replay_gain) {
								cross_gain_in = gain(cross_gain_in, output.next_replay_gain);
							}
							gainL = output.gainL;
							gainR = output.gainR;
							if (output.invert) { gainL = -gainL; gainR = -gainR; }
							cross_ptr = (s32_t *)(output.fade_end + cur_f * frame_bytes);
						} else {
							LOG_INFO("unable to continue crossfade - too few samples or multichannel");
							output.fade = FADE_INACTIVE;
						}
					}
				}
			}
		}

		if (!output.is_bitstream) {
			unsigned ch;
			for (ch = 0; ch < output.out_channels && ch < MAX_CHANNELS; ++ch) {
				output.gain[ch] = (ch == 1 || ch == 5 || ch == 7) ? gainR : gainL;
			}
		}

		IF_DSD(
			if (output.outfmt != PCM) {
				flags = 0;
			}
		)

		if (!silence && cont_frames == 0) {
			// Single frame straddles outputbuf->wrap after a mid-buffer stride change
			static u8_t wrap_scratch[MAX_CHANNELS * sizeof(s32_t)];
			size_t part1 = outputbuf->wrap - outputbuf->readp;
			u8_t *saved_readp = outputbuf->readp;
			memcpy(wrap_scratch, outputbuf->readp, part1);
			memcpy(wrap_scratch + part1, outputbuf->buf, frame_bytes - part1);
			outputbuf->readp = wrap_scratch;
			wrote = output.write_cb(1, false, gainL, gainR, flags, cross_gain_in, cross_gain_out, &cross_ptr);
			outputbuf->readp = saved_readp;
			if (wrote <= 0) {
				frames -= size;
				break;
			}
			out_frames = 1;
			size -= 1;
			_buf_inc_readp(outputbuf, frame_bytes);
			output.frames_played += 1;
			continue;
		}

		out_frames = !silence ? min(size, cont_frames) : size;

		wrote = output.write_cb(out_frames, silence, gainL, gainR, flags, cross_gain_in, cross_gain_out, &cross_ptr);

		if (wrote <= 0) {
			frames -= size;
			break;
		} else {
			out_frames = (frames_t)wrote;
		}

		size -= out_frames;

		_vis_export(outputbuf, &output, out_frames, silence);

		if (!silence) {
			_buf_inc_readp(outputbuf, out_frames * frame_bytes);
			output.frames_played += out_frames;
		}
	}

	LOG_SDEBUG("wrote %u frames", frames);

	return frames;
}

void _checkfade(bool start) {
	frames_t bytes;
	unsigned frame_bytes = output_frame_bytes(output.next_channels, output.next_is_bitstream);

	if (output.next_is_bitstream || output.fade_mode == FADE_NONE) {
		return;
	}

	LOG_INFO("fade mode: %u duration: %u %s", output.fade_mode, output.fade_secs, start ? "track-start" : "track-end");

	bytes = output.next_sample_rate * frame_bytes * output.fade_secs;
	if (output.fade_mode == FADE_INOUT) {
		/* align on a frame boundary */
		bytes = ((bytes / 2) / frame_bytes) * frame_bytes;
	}

	if (start && (output.fade_mode == FADE_IN || (output.fade_mode == FADE_INOUT && _buf_used(outputbuf) == 0))) {
		bytes = min(bytes, outputbuf->size - frame_bytes); // shorter than full buffer otherwise start and end align
		LOG_INFO("fade IN: %u frames", bytes / frame_bytes);
		output.fade = FADE_DUE;
		output.fade_dir = FADE_UP;
		output.fade_start = outputbuf->writep;
		output.fade_end = output.fade_start + bytes;
		if (output.fade_end >= outputbuf->wrap) {
			output.fade_end -= outputbuf->size;
		}
	}

	if (!start && (output.fade_mode == FADE_OUT || output.fade_mode == FADE_INOUT)) {
		bytes = min(_buf_used(outputbuf), bytes);
		LOG_INFO("fade %s: %u frames", output.fade_mode == FADE_INOUT ? "IN-OUT" : "OUT", bytes / frame_bytes);
		output.fade = FADE_DUE;
		output.fade_dir = FADE_DOWN;
		output.fade_start = outputbuf->writep - bytes;
		if (output.fade_start < outputbuf->buf) {
			output.fade_start += outputbuf->size;
		}
		output.fade_end = outputbuf->writep;
	}

	if (start && output.fade_mode == FADE_CROSSFADE) {
		if (_buf_used(outputbuf) != 0) {
			if (output.next_sample_rate != output.current_sample_rate) {
				LOG_INFO("crossfade disabled as sample rates differ");
				return;
			}
			bytes = min(bytes, _buf_used(outputbuf));               // max of current remaining samples from previous track
			bytes = min(bytes, (frames_t)(outputbuf->size * 0.9));  // max of 90% of outputbuf as we consume additional buffer during crossfade
			if (output.next_channels != 2 || output.out_channels != 2) {
				LOG_INFO("crossfade disabled for multichannel audio");
				return;
			}
			LOG_INFO("CROSSFADE: %u frames", bytes / frame_bytes);
			output.fade = FADE_DUE;
			output.fade_dir = FADE_CROSS;
			output.fade_start = outputbuf->writep - bytes;
			if (output.fade_start < outputbuf->buf) {
				output.fade_start += outputbuf->size;
			}
			output.fade_end = outputbuf->writep;
			output.track_start = output.fade_start;
		} else if (outputbuf->size == OUTPUTBUF_SIZE && outputbuf->readp == outputbuf->buf) {
			// if default setting used and nothing in buffer attempt to resize to provide full crossfade support
			LOG_INFO("resize outputbuf for crossfade");
			_buf_resize(outputbuf, OUTPUTBUF_SIZE_CROSSFADE);
#if LINUX || FREEBSD
			touch_memory(outputbuf->buf, outputbuf->size);
#endif
		}
	}
}

void output_init_common(log_level level, const char *device, unsigned output_buf_size, unsigned rates[], unsigned idle) {
	unsigned i;

	loglevel = level;

	// Align to 96 bytes (LCM of 4, 8, 16, 24, 32) so 2ch/6ch/8ch LPCM and bitstream frames never split at wrap
	output_buf_size = output_buf_size - (output_buf_size % (3 * MAX_CHANNELS * sizeof(s32_t)));
	LOG_DEBUG("outputbuf size: %u", output_buf_size);

	buf_init(outputbuf, output_buf_size);
	if (!outputbuf->buf) {
		LOG_ERROR("unable to malloc output buffer");
		exit(1);
	}

	silencebuf = malloc(MAX_SILENCE_FRAMES * MAX_CHANNELS * sizeof(s32_t));
	if (!silencebuf) {
		LOG_ERROR("unable to malloc silence buffer");
		exit(1);
	}
	memset(silencebuf, 0, MAX_SILENCE_FRAMES * MAX_CHANNELS * sizeof(s32_t));

	IF_DSD(
		silencebuf_dsd = malloc(MAX_SILENCE_FRAMES * BYTES_PER_FRAME);
		if (!silencebuf_dsd) {
			LOG_ERROR("unable to malloc silence dsd buffer");
			exit(1);
		}
		dsd_silence_frames((u32_t *)silencebuf_dsd, MAX_SILENCE_FRAMES);
	)

	LOG_DEBUG("idle timeout: %u", idle);

	output.state = idle ? OUTPUT_OFF: OUTPUT_STOPPED;
	output.device = device;
	output.out_channels = 2;
	output.next_channels = 2;
	output.is_bitstream = false;
	output.next_is_bitstream = false;
	output.bitstream_format = 0;
	output.next_bitstream_format = 0;
	for (i = 0; i < MAX_CHANNELS; ++i) {
		output.gain[i] = FIXED_ONE;
	}
	output.fade = FADE_INACTIVE;
	output.invert = false;
	output.error_opening = false;
	output.idle_to = (u32_t) idle;

	/* Skip test_open for stdout, set default sample rates */
	if ( output.device[0] == '-' || user_rates ) {
		for (i = 0; i < MAX_SUPPORTED_SAMPLERATES; ++i) {
			output.supported_rates[i] = rates[i];
		}
	}
	else {
		if (!test_open(output.device, output.supported_rates, user_rates)) {
			LOG_ERROR("unable to open output device: %s", output.device);
			exit(1);
		}
	}

	// set initial sample rate, preferring 44100
	for (i = 0; i < MAX_SUPPORTED_SAMPLERATES; ++i) {
		if (output.supported_rates[i] == 44100) {
			output.default_sample_rate = 44100;
			break;
		}
	}
	if (!output.default_sample_rate) {
		output.default_sample_rate = output.supported_rates[0];
	}

	output.current_sample_rate = output.default_sample_rate;

	if (loglevel >= lINFO) {
		char rates_buf[10 * MAX_SUPPORTED_SAMPLERATES] = "";
		for (i = 0; output.supported_rates[i]; ++i) {
			char s[10];
			sprintf(s, "%d ", output.supported_rates[i]);
			strcat(rates_buf, s);
		}
		LOG_INFO("supported rates: %s", rates_buf);
	}
}

void output_close_common(void) {
	buf_destroy(outputbuf);
	free(silencebuf);
	IF_DSD(
		free(silencebuf_dsd);
	)
}

void output_flush(void) {
	LOG_INFO("flush output buffer (full)");
	buf_flush(outputbuf);
	LOCK;
	output.fade = FADE_INACTIVE;
	output.is_bitstream = false;
	output.next_is_bitstream = false;
	output.bitstream_format = 0;
	output.next_bitstream_format = 0;
	output.out_channels = 2;
	output.next_channels = 2;
	if (output.state != OUTPUT_OFF) {
		output.state = OUTPUT_STOPPED;
		output.stop_time = gettime_ms();
		if (output.error_opening) {
			output.current_sample_rate = output.default_sample_rate;
		}
		output.delay_active = false;
	}
	output.frames_played = 0;
	UNLOCK;
}

bool output_flush_streaming(void) {
	bool flushed;
	LOG_INFO("flush output buffer (streaming)");
	LOCK;
	flushed = output.track_start != NULL;
	if (output.track_start) {
		outputbuf->writep = output.track_start;
		output.track_start = NULL;
	}
	UNLOCK;
	return flushed;
}
