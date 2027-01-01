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

// Windows WASAPI Exclusive Mode output (Multichannel LPCM & IEC 61937 HDMI Bitstream)

#define COBJMACROS
#include "squeezelite.h"

#if WASAPI

#include <objbase.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <propsys.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>

#ifndef AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED
#define AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED ((HRESULT)0x88890019L)
#endif
#ifndef AUDCLNT_E_INVALID_DEVICE_PERIOD
#define AUDCLNT_E_INVALID_DEVICE_PERIOD   ((HRESULT)0x88890020L)
#endif
#ifndef AUDCLNT_E_DEVICE_INVALIDATED
#define AUDCLNT_E_DEVICE_INVALIDATED      ((HRESULT)0x88890004L)
#endif

#ifndef KSAUDIO_SPEAKER_STEREO
#define KSAUDIO_SPEAKER_STEREO            (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)
#endif
#ifndef KSAUDIO_SPEAKER_5POINT1
#define KSAUDIO_SPEAKER_5POINT1           (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER | SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT)
#endif
#ifndef KSAUDIO_SPEAKER_5POINT1_SURROUND
#define KSAUDIO_SPEAKER_5POINT1_SURROUND  (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER | SPEAKER_LOW_FREQUENCY | SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT)
#endif
#ifndef KSAUDIO_SPEAKER_7POINT1
#define KSAUDIO_SPEAKER_7POINT1           (KSAUDIO_SPEAKER_5POINT1 | SPEAKER_FRONT_LEFT_OF_CENTER | SPEAKER_FRONT_RIGHT_OF_CENTER)
#endif
#ifndef KSAUDIO_SPEAKER_7POINT1_SURROUND
#define KSAUDIO_SPEAKER_7POINT1_SURROUND  (KSAUDIO_SPEAKER_5POINT1 | SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT)
#endif

// Explicit COM CLSIDs, IIDs, PROPERTYKEY, and IEC 61937 SubFormat GUIDs (avoids initguid/libuuid conflicts)
static const CLSID SL_CLSID_MMDeviceEnumerator =
	{ 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } };
static const IID SL_IID_IMMDeviceEnumerator =
	{ 0xa95664d2, 0x9614, 0x4f35, { 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6 } };
static const IID SL_IID_IAudioClient =
	{ 0x1cb9ad4c, 0xdbfa, 0x4c32, { 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2 } };
static const IID SL_IID_IAudioRenderClient =
	{ 0xf294acfc, 0x3146, 0x4483, { 0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2 } };
static const PROPERTYKEY SL_PKEY_Device_FriendlyName =
	{ { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };

static const GUID SL_KSDATAFORMAT_SUBTYPE_PCM =
	{ 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_DIGITAL_PLUS =
	{ 0x0000000a, 0x0cea, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID SL_KSDATAFORMAT_SUBTYPE_IEC61937_DTS_HD =
	{ 0x0000000b, 0x0cea, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID SL_KSDATAFORMAT_SUBTYPE_IEC61937_DTS_HD_ALT =
	{ 0x0000010b, 0x0cea, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_MLP =
	{ 0x0000000c, 0x0cea, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_MAT20 =
	{ 0x00000014, 0x0cea, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_MAT21 =
	{ 0x00000015, 0x0cea, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

typedef struct {
	WAVEFORMATEXTENSIBLE FormatExt;
	DWORD dwEncodedSamplesPerSec;
	DWORD dwEncodedChannelCount;
	DWORD dwAverageBytesPerSec;
} SL_WAVEFORMATEXTENSIBLE_IEC61937;

typedef char sl_check_iec61937_size[(sizeof(SL_WAVEFORMATEXTENSIBLE_IEC61937) == 52) ? 1 : -1];

typedef enum {
	WASAPI_FMT_AUTO = 0,
	WASAPI_FMT_32,
	WASAPI_FMT_24_IN_32,
	WASAPI_FMT_24_3,
	WASAPI_FMT_16
} wasapi_fmt_pref;

struct pcm_fmt_cand {
	WORD container_bits;
	WORD valid_bits;
	output_format pack_fmt;
	const char *label;
};

static const struct pcm_fmt_cand pcm_candidates[] = {
	{ 32, 32, S32_LE,   "S32_LE (32-bit)" },
	{ 32, 24, S32_LE,   "S24_in_32_LE (24-bit MSB)" },
	{ 24, 24, S24_3LE,  "S24_3LE (24-bit packed)" },
	{ 16, 16, S16_LE,   "S16_LE (16-bit)" },
};

static struct {
	IMMDevice *device;
	IAudioClient *client;
	IAudioRenderClient *render;
	HANDLE event;
	UINT32 buffer_frames;
	unsigned hw_frame_bytes;
	unsigned rate;
	unsigned channels;
	bool is_bitstream;
	char bitstream_format;
#if DSD
	dsd_format outfmt;
#endif
	wasapi_fmt_pref configured_fmt;
	u8_t *dst_ptr;
	frames_t frames_left;
	char active_name[256];
} wasapi;

static log_level loglevel;
static volatile bool running = true;
static thread_type thread = NULL;

extern struct outputstate output;
extern struct buffer *outputbuf;
extern u8_t *silencebuf;
#if DSD
extern u8_t *silencebuf_dsd;
#endif

#define LOCK   mutex_lock(outputbuf->mutex)
#define UNLOCK mutex_unlock(outputbuf->mutex)

static bool com_init_thread(bool *need_uninit) {
	HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if (SUCCEEDED(hr)) {
		*need_uninit = true;
		return true;
	}
	if (hr == RPC_E_CHANGED_MODE) {
		*need_uninit = false;
		return true;
	}
	LOG_ERROR("CoInitializeEx failed: 0x%08lx", (unsigned long)hr);
	*need_uninit = false;
	return false;
}

static void wide_to_utf8(const WCHAR *wstr, char *out, size_t out_len) {
	if (!out || out_len == 0) return;
	out[0] = '\0';
	if (!wstr) return;
	int n = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out, (int)out_len, NULL, NULL);
	if (n <= 0) {
		out[0] = '\0';
	}
}

static void get_device_friendly_name(IMMDevice *dev, char *out, size_t out_len) {
	IPropertyStore *props = NULL;
	PROPVARIANT pv;
	out[0] = '\0';

	PropVariantInit(&pv);
	if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &props)) && props) {
		if (SUCCEEDED(IPropertyStore_GetValue(props, &SL_PKEY_Device_FriendlyName, &pv))) {
			if (pv.vt == VT_LPWSTR && pv.pwszVal) {
				wide_to_utf8(pv.pwszVal, out, out_len);
			}
			PropVariantClear(&pv);
		}
		IPropertyStore_Release(props);
	}
	if (!out[0]) {
		snprintf(out, out_len, "Unknown Audio Endpoint");
	}
}

static IMMDeviceEnumerator *create_enumerator(void) {
	IMMDeviceEnumerator *enumerator = NULL;
	HRESULT hr = CoCreateInstance(&SL_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
	                              &SL_IID_IMMDeviceEnumerator, (void **)&enumerator);
	if (FAILED(hr) || !enumerator) {
		LOG_ERROR("CoCreateInstance(MMDeviceEnumerator) failed: 0x%08lx", (unsigned long)hr);
		return NULL;
	}
	return enumerator;
}

static IMMDevice *wasapi_resolve_device(IMMDeviceEnumerator *enumerator, const char *device_spec,
                                        char *name_out, size_t name_len) {
	IMMDevice *matched = NULL;
	IMMDeviceCollection *coll = NULL;
	HRESULT hr;

	if (!device_spec || !device_spec[0] || !strcmp(device_spec, "default")) {
		hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eRender, eMultimedia, &matched);
		if (SUCCEEDED(hr) && matched) {
			if (name_out) get_device_friendly_name(matched, name_out, name_len);
			return matched;
		}
		return NULL;
	}

	// Check if device_spec is a pure non-negative integer index
	bool is_index = true;
	for (const char *p = device_spec; *p; ++p) {
		if (*p < '0' || *p > '9') {
			is_index = false;
			break;
		}
	}

	// Check if device_spec is a raw Windows endpoint ID "{0.0.0.00000000}..."
	if (device_spec[0] == '{') {
		WCHAR wid[256];
		if (MultiByteToWideChar(CP_UTF8, 0, device_spec, -1, wid, 256) > 0) {
			if (SUCCEEDED(IMMDeviceEnumerator_GetDevice(enumerator, wid, &matched)) && matched) {
				if (name_out) get_device_friendly_name(matched, name_out, name_len);
				return matched;
			}
		}
	}

	hr = IMMDeviceEnumerator_EnumAudioEndpoints(enumerator, eRender, DEVICE_STATE_ACTIVE, &coll);
	if (FAILED(hr) || !coll) {
		return NULL;
	}

	UINT count = 0;
	IMMDeviceCollection_GetCount(coll, &count);

	if (is_index) {
		UINT idx = (UINT)atoi(device_spec);
		if (idx < count) {
			if (SUCCEEDED(IMMDeviceCollection_Item(coll, idx, &matched)) && matched) {
				if (name_out) get_device_friendly_name(matched, name_out, name_len);
			}
		}
		IMMDeviceCollection_Release(coll);
		return matched;
	}

	// Exact or case-insensitive substring match against FriendlyName
	IMMDevice *substr_match = NULL;
	char substr_name[256] = "";

	for (UINT i = 0; i < count; ++i) {
		IMMDevice *item = NULL;
		if (SUCCEEDED(IMMDeviceCollection_Item(coll, i, &item)) && item) {
			char fname[256];
			get_device_friendly_name(item, fname, sizeof(fname));
			if (!strcasecmp(fname, device_spec)) {
				matched = item;
				if (name_out) snprintf(name_out, name_len, "%s", fname);
				break;
			}
			if (!substr_match && strcasestr(fname, device_spec)) {
				substr_match = item;
				snprintf(substr_name, sizeof(substr_name), "%s", fname);
			} else {
				IMMDevice_Release(item);
			}
		}
	}

	if (matched && substr_match) {
		IMMDevice_Release(substr_match);
	} else if (!matched && substr_match) {
		matched = substr_match;
		if (name_out) snprintf(name_out, name_len, "%s", substr_name);
	}

	IMMDeviceCollection_Release(coll);
	return matched;
}

void list_devices(void) {
	bool need_uninit = false;
	if (!com_init_thread(&need_uninit)) return;

	IMMDeviceEnumerator *enumerator = create_enumerator();
	if (!enumerator) {
		if (need_uninit) CoUninitialize();
		return;
	}

	WCHAR *def_id = NULL;
	IMMDevice *def_dev = NULL;
	if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eRender, eMultimedia, &def_dev)) && def_dev) {
		IMMDevice_GetId(def_dev, &def_id);
		IMMDevice_Release(def_dev);
	}

	IMMDeviceCollection *coll = NULL;
	if (SUCCEEDED(IMMDeviceEnumerator_EnumAudioEndpoints(enumerator, eRender, DEVICE_STATE_ACTIVE, &coll)) && coll) {
		UINT count = 0;
		IMMDeviceCollection_GetCount(coll, &count);
		printf("Output devices (WASAPI Exclusive):\n");
		for (UINT i = 0; i < count; ++i) {
			IMMDevice *dev = NULL;
			if (SUCCEEDED(IMMDeviceCollection_Item(coll, i, &dev)) && dev) {
				char fname[256];
				WCHAR *id = NULL;
				bool is_def = false;
				get_device_friendly_name(dev, fname, sizeof(fname));
				if (SUCCEEDED(IMMDevice_GetId(dev, &id)) && id) {
					if (def_id && !wcscmp(id, def_id)) is_def = true;
					CoTaskMemFree(id);
				}
				printf("  %u - %s%s\n", i, fname, is_def ? " [default]" : "");
				IMMDevice_Release(dev);
			}
		}
		printf("\n");
		IMMDeviceCollection_Release(coll);
	}

	if (def_id) CoTaskMemFree(def_id);
	IMMDeviceEnumerator_Release(enumerator);
	if (need_uninit) CoUninitialize();
}

void set_volume(unsigned left, unsigned right) {
	LOG_DEBUG("setting internal gain left: %u right: %u", left, right);
	LOCK;
	output.gainL = left;
	output.gainR = right;
	UNLOCK;
}

static void build_pcm_wfex(WAVEFORMATEXTENSIBLE *wfex, unsigned rate, unsigned channels,
                           DWORD ch_mask, WORD container_bits, WORD valid_bits) {
	memset(wfex, 0, sizeof(*wfex));
	wfex->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
	wfex->Format.nChannels = (WORD)channels;
	wfex->Format.nSamplesPerSec = rate;
	wfex->Format.wBitsPerSample = container_bits;
	wfex->Format.nBlockAlign = (WORD)(channels * (container_bits / 8));
	wfex->Format.nAvgBytesPerSec = rate * wfex->Format.nBlockAlign;
	wfex->Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
	wfex->Samples.wValidBitsPerSample = valid_bits;
	wfex->dwChannelMask = ch_mask;
	wfex->SubFormat = SL_KSDATAFORMAT_SUBTYPE_PCM;
}

static bool pcm_cand_allowed(size_t idx, wasapi_fmt_pref pref) {
	switch (pref) {
	case WASAPI_FMT_32:       return idx == 0;
	case WASAPI_FMT_24_IN_32: return idx == 1;
	case WASAPI_FMT_24_3:     return idx == 2;
	case WASAPI_FMT_16:       return idx == 3;
	default:                  return true;
	}
}

bool test_open(const char *device, unsigned rates[], bool userdef_rates) {
	bool need_uninit = false;
	if (!com_init_thread(&need_uninit)) return false;

	IMMDeviceEnumerator *enumerator = create_enumerator();
	if (!enumerator) {
		if (need_uninit) CoUninitialize();
		return false;
	}

	char dev_name[256] = "";
	IMMDevice *dev = wasapi_resolve_device(enumerator, device, dev_name, sizeof(dev_name));
	if (!dev) {
		LOG_ERROR("WASAPI device '%s' not found", device ? device : "default");
		IMMDeviceEnumerator_Release(enumerator);
		if (need_uninit) CoUninitialize();
		return false;
	}

	IAudioClient *client = NULL;
	HRESULT hr = IMMDevice_Activate(dev, &SL_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client);
	if (FAILED(hr) || !client) {
		LOG_ERROR("IMMDevice::Activate(IAudioClient) failed on '%s': 0x%08lx", dev_name, (unsigned long)hr);
		IMMDevice_Release(dev);
		IMMDeviceEnumerator_Release(enumerator);
		if (need_uninit) CoUninitialize();
		return false;
	}

	LOG_INFO("probing WASAPI Exclusive rates on: %s", dev_name);

	if (!userdef_rates) {
		unsigned ref[] TEST_RATES;
		unsigned ind = 0;
		for (unsigned i = 0; ref[i]; ++i) {
			bool rate_ok = false;
			for (size_t f = 0; f < sizeof(pcm_candidates) / sizeof(pcm_candidates[0]); ++f) {
				if (!pcm_cand_allowed(f, wasapi.configured_fmt)) continue;
				WAVEFORMATEXTENSIBLE wfex;
				build_pcm_wfex(&wfex, ref[i], 2, KSAUDIO_SPEAKER_STEREO,
				               pcm_candidates[f].container_bits, pcm_candidates[f].valid_bits);
				if (IAudioClient_IsFormatSupported(client, AUDCLNT_SHAREMODE_EXCLUSIVE,
				                                   (WAVEFORMATEX *)&wfex, NULL) == S_OK) {
					rate_ok = true;
					break;
				}
			}
			if (rate_ok) {
				rates[ind++] = ref[i];
			} else {
				LOG_DEBUG("sample rate %u not supported in WASAPI Exclusive", ref[i]);
			}
		}
	}

	IAudioClient_Release(client);
	IMMDevice_Release(dev);
	IMMDeviceEnumerator_Release(enumerator);
	if (need_uninit) CoUninitialize();

	if (!rates[0] && !userdef_rates) {
		LOG_ERROR("no supported WASAPI Exclusive sample rates found on '%s'", dev_name);
		return false;
	}

	return true;
}

static bool wasapi_device_present(IMMDeviceEnumerator *enumerator, const char *device) {
	IMMDevice *dev = wasapi_resolve_device(enumerator, device, NULL, 0);
	if (dev) {
		IMMDevice_Release(dev);
		return true;
	}
	return false;
}

static void wasapi_close(void) {
	if (wasapi.client) {
		IAudioClient_Stop(wasapi.client);
		IAudioClient_Reset(wasapi.client);
	}
	if (wasapi.render) {
		IAudioRenderClient_Release(wasapi.render);
		wasapi.render = NULL;
	}
	if (wasapi.client) {
		IAudioClient_Release(wasapi.client);
		wasapi.client = NULL;
	}
	if (wasapi.device) {
		IMMDevice_Release(wasapi.device);
		wasapi.device = NULL;
	}
	if (wasapi.event) {
		CloseHandle(wasapi.event);
		wasapi.event = NULL;
	}
	wasapi.rate = 0;
	wasapi.channels = 0;
	wasapi.is_bitstream = false;
	wasapi.bitstream_format = 0;
	wasapi.buffer_frames = 0;
	wasapi.hw_frame_bytes = 0;
	wasapi.dst_ptr = NULL;
	wasapi.frames_left = 0;
}

// Configure output.chmap to permute Squeezelite's internal CEA-861 channel order
// (0=FL, 1=FR, 2=RL, 3=RR, 4=FC, 5=LFE, 6=SL, 7=SR) into Windows WAVEFORMATEXTENSIBLE
// bit-ascending channel order (FL, FR, FC, LFE, BL/SL, BR/SR[, SL, SR]).
static void wasapi_update_chmap(unsigned channels, bool is_bitstream) {
	if (is_bitstream || channels <= 2) {
		output.chmap_active = false;
		return;
	}

	static const signed char win_chmap_6[MAX_CHANNELS] = { 0, 1, 4, 5, 2, 3, -1, -1 };
	static const signed char win_chmap_8[MAX_CHANNELS] = { 0, 1, 4, 5, 2, 3,  6,  7 };
	const signed char *src = (channels == 6) ? win_chmap_6 : win_chmap_8;

	for (unsigned i = 0; i < MAX_CHANNELS; ++i) {
		output.chmap[i] = src[i];
	}
	output.chmap_active = true;
	LOG_INFO("WASAPI LPCM chmap active (ch=%u): [%d,%d,%d,%d,%d,%d,%d,%d]", channels,
	         output.chmap[0], output.chmap[1], output.chmap[2], output.chmap[3],
	         output.chmap[4], output.chmap[5], output.chmap[6], output.chmap[7]);
}

static bool negotiate_lpcm_format(IAudioClient *client, unsigned rate, unsigned channels,
                                  SL_WAVEFORMATEXTENSIBLE_IEC61937 *out_wf, output_format *out_pack_fmt,
                                  const char **out_desc) {
	DWORD masks[3];
	unsigned n_masks = 0;

	if (channels == 2) {
		masks[n_masks++] = KSAUDIO_SPEAKER_STEREO;
	} else if (channels == 6) {
		masks[n_masks++] = KSAUDIO_SPEAKER_5POINT1_SURROUND;
		masks[n_masks++] = KSAUDIO_SPEAKER_5POINT1;
	} else if (channels == 8) {
		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1_SURROUND;
		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1;
	} else {
		return false;
	}

	for (unsigned m = 0; m < n_masks; ++m) {
		for (size_t f = 0; f < sizeof(pcm_candidates) / sizeof(pcm_candidates[0]); ++f) {
			if (!pcm_cand_allowed(f, wasapi.configured_fmt)) continue;
#if DSD
			if (output.outfmt == DOP_S24_3LE && pcm_candidates[f].pack_fmt != S24_3LE) continue;
			if ((output.outfmt == DOP || output.outfmt == DOP_S24_LE) && pcm_candidates[f].pack_fmt == S16_LE) continue;
#endif
			memset(out_wf, 0, sizeof(*out_wf));
			build_pcm_wfex(&out_wf->FormatExt, rate, channels, masks[m],
			               pcm_candidates[f].container_bits, pcm_candidates[f].valid_bits);
			HRESULT hr = IAudioClient_IsFormatSupported(client, AUDCLNT_SHAREMODE_EXCLUSIVE,
			                                            (WAVEFORMATEX *)&out_wf->FormatExt, NULL);
			if (hr == S_OK) {
				*out_pack_fmt = pcm_candidates[f].pack_fmt;
				*out_desc = pcm_candidates[f].label;
				return true;
			}
		}
	}

	// Fallback: return default 24-in-32 descriptor so Initialize() can report exact driver HRESULT
	memset(out_wf, 0, sizeof(*out_wf));
	build_pcm_wfex(&out_wf->FormatExt, rate, channels, masks[0], 32, 24);
	*out_pack_fmt = S32_LE;
	*out_desc = "S24_in_32_LE (unprobed fallback)";
	return true;
}

static void build_iec61937_wf(SL_WAVEFORMATEXTENSIBLE_IEC61937 *iec, unsigned link_rate,
                              unsigned link_channels, DWORD ch_mask, const GUID *subfmt,
                              DWORD enc_rate, DWORD enc_channels, bool use_ext_iec) {
	memset(iec, 0, sizeof(*iec));
	iec->FormatExt.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
	iec->FormatExt.Format.nChannels = (WORD)link_channels;
	iec->FormatExt.Format.nSamplesPerSec = link_rate;
	iec->FormatExt.Format.wBitsPerSample = 16;
	iec->FormatExt.Format.nBlockAlign = (WORD)(link_channels * 2);
	iec->FormatExt.Format.nAvgBytesPerSec = link_rate * iec->FormatExt.Format.nBlockAlign;
	iec->FormatExt.Format.cbSize = use_ext_iec
		? (WORD)(sizeof(SL_WAVEFORMATEXTENSIBLE_IEC61937) - sizeof(WAVEFORMATEX))
		: (WORD)(sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX));
	iec->FormatExt.Samples.wValidBitsPerSample = 16;
	iec->FormatExt.dwChannelMask = ch_mask;
	iec->FormatExt.SubFormat = *subfmt;
	iec->dwEncodedSamplesPerSec = enc_rate;
	iec->dwEncodedChannelCount = enc_channels;
	iec->dwAverageBytesPerSec = 0;
}

static bool negotiate_bitstream_format(IAudioClient *client, unsigned link_rate, unsigned link_channels,
                                       char bfmt, SL_WAVEFORMATEXTENSIBLE_IEC61937 *out_wf,
                                       const char **out_desc) {
	const GUID *guids[4];
	const char *gnames[4];
	unsigned n_guids = 0;

	DWORD masks[4];
	unsigned n_masks = 0;

	DWORD enc_rates[3];
	unsigned n_rates = 0;

	unsigned base_rate = link_rate / 4;
	if (base_rate == 0) base_rate = 48000;

	if (bfmt == 'E') {
		guids[n_guids] = &SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_DIGITAL_PLUS;
		gnames[n_guids++] = "IEC61937_DOLBY_DIGITAL_PLUS";

		masks[n_masks++] = KSAUDIO_SPEAKER_5POINT1;
		masks[n_masks++] = KSAUDIO_SPEAKER_5POINT1_SURROUND;
		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1_SURROUND;
		masks[n_masks++] = KSAUDIO_SPEAKER_STEREO;

		enc_rates[n_rates++] = base_rate;
	} else if (bfmt == 'T') {
		guids[n_guids] = &SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_MLP;
		gnames[n_guids++] = "IEC61937_DOLBY_MLP (TrueHD MAT 1.0)";
		guids[n_guids] = &SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_MAT20;
		gnames[n_guids++] = "IEC61937_DOLBY_MAT20";
		guids[n_guids] = &SL_KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_MAT21;
		gnames[n_guids++] = "IEC61937_DOLBY_MAT21";

		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1;
		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1_SURROUND;
		masks[n_masks++] = KSAUDIO_SPEAKER_5POINT1;

		enc_rates[n_rates++] = base_rate;
		enc_rates[n_rates++] = base_rate * 2;
		enc_rates[n_rates++] = link_rate;
	} else if (bfmt == 'H') {
		guids[n_guids] = &SL_KSDATAFORMAT_SUBTYPE_IEC61937_DTS_HD;
		gnames[n_guids++] = "IEC61937_DTS_HD";
		guids[n_guids] = &SL_KSDATAFORMAT_SUBTYPE_IEC61937_DTS_HD_ALT;
		gnames[n_guids++] = "IEC61937_DTS_HD (0x010b)";

		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1_SURROUND;
		masks[n_masks++] = KSAUDIO_SPEAKER_7POINT1;
		masks[n_masks++] = KSAUDIO_SPEAKER_5POINT1;

		enc_rates[n_rates++] = base_rate;
		enc_rates[n_rates++] = base_rate * 2;
		enc_rates[n_rates++] = link_rate;
	} else {
		LOG_ERROR("unknown bitstream format code: '%c' (%d)", bfmt ? bfmt : '?', (int)bfmt);
		return false;
	}

	// Probe 52-byte WAVEFORMATEXTENSIBLE_IEC61937 (cbSize=34) first, then 40-byte WAVEFORMATEXTENSIBLE (cbSize=22)
	for (int ext_mode = 1; ext_mode >= 0; --ext_mode) {
		bool use_ext = (ext_mode == 1);
		for (unsigned g = 0; g < n_guids; ++g) {
			for (unsigned m = 0; m < n_masks; ++m) {
				DWORD enc_ch = (masks[m] == KSAUDIO_SPEAKER_STEREO) ? 2 :
				               ((masks[m] == KSAUDIO_SPEAKER_5POINT1 || masks[m] == KSAUDIO_SPEAKER_5POINT1_SURROUND) ? 6 : 8);
				for (unsigned r = 0; r < n_rates; ++r) {
					build_iec61937_wf(out_wf, link_rate, link_channels, masks[m],
					                  guids[g], enc_rates[r], enc_ch, use_ext);
					HRESULT hr = IAudioClient_IsFormatSupported(client, AUDCLNT_SHAREMODE_EXCLUSIVE,
					                                            (WAVEFORMATEX *)out_wf, NULL);
					if (hr == S_OK) {
						*out_desc = gnames[g];
						return true;
					}
					if (!use_ext) break; // enc_rate is not part of 40-byte WAVEFORMATEXTENSIBLE
				}
			}
		}
	}

	// Fallback to canonical Microsoft descriptor so Initialize() logs the exact driver HRESULT
	DWORD def_mask = (bfmt == 'E') ? KSAUDIO_SPEAKER_5POINT1 :
	                 ((bfmt == 'T') ? KSAUDIO_SPEAKER_7POINT1 : KSAUDIO_SPEAKER_7POINT1_SURROUND);
	DWORD def_enc_ch = (bfmt == 'E') ? 6 : 8;
	build_iec61937_wf(out_wf, link_rate, link_channels, def_mask, guids[0], base_rate, def_enc_ch, true);
	*out_desc = gnames[0];
	return true;
}

static int wasapi_open(IMMDeviceEnumerator *enumerator, const char *device_spec, unsigned sample_rate) {
	wasapi_close();

	unsigned target_channels = output.out_channels ? output.out_channels : 2;
	bool is_bitstream = output.is_bitstream;
	char bfmt = output.bitstream_format;

	wasapi.device = wasapi_resolve_device(enumerator, device_spec, wasapi.active_name, sizeof(wasapi.active_name));
	if (!wasapi.device) {
		LOG_ERROR("WASAPI endpoint '%s' not available", device_spec ? device_spec : "default");
		return -1;
	}

	HRESULT hr = IMMDevice_Activate(wasapi.device, &SL_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&wasapi.client);
	if (FAILED(hr) || !wasapi.client) {
		LOG_ERROR("Activate(IAudioClient) failed on '%s': 0x%08lx", wasapi.active_name, (unsigned long)hr);
		wasapi_close();
		return -1;
	}

	SL_WAVEFORMATEXTENSIBLE_IEC61937 wf;
	output_format pack_fmt = S32_LE;
	const char *fmt_desc = "";

	if (is_bitstream) {
		if (!negotiate_bitstream_format(wasapi.client, sample_rate, target_channels, bfmt, &wf, &fmt_desc)) {
			wasapi_close();
			return -1;
		}
		pack_fmt = S16_LE;
	} else {
		if (!negotiate_lpcm_format(wasapi.client, sample_rate, target_channels, &wf, &pack_fmt, &fmt_desc)) {
			LOG_ERROR("unsupported LPCM configuration: rate=%u ch=%u", sample_rate, target_channels);
			wasapi_close();
			return -1;
		}
	}

	REFERENCE_TIME def_period = 100000; // 10 ms fallback
	REFERENCE_TIME min_period = 30000;
	IAudioClient_GetDevicePeriod(wasapi.client, &def_period, &min_period);

	REFERENCE_TIME req_period = (REFERENCE_TIME)output.buffer * 10000;
	if (req_period < min_period) req_period = def_period;

	DWORD stream_flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST;

	hr = IAudioClient_Initialize(wasapi.client, AUDCLNT_SHAREMODE_EXCLUSIVE, stream_flags,
	                             req_period, req_period, (WAVEFORMATEX *)&wf, NULL);

	if (hr == AUDCLNT_E_INVALID_DEVICE_PERIOD || hr == E_INVALIDARG) {
		LOG_DEBUG("period %lld (100ns) rejected (0x%08lx), retrying default period %lld",
		          (long long)req_period, (unsigned long)hr, (long long)def_period);
		IAudioClient_Release(wasapi.client);
		wasapi.client = NULL;
		hr = IMMDevice_Activate(wasapi.device, &SL_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&wasapi.client);
		if (SUCCEEDED(hr) && wasapi.client) {
			req_period = def_period;
			hr = IAudioClient_Initialize(wasapi.client, AUDCLNT_SHAREMODE_EXCLUSIVE, stream_flags,
			                             req_period, req_period, (WAVEFORMATEX *)&wf, NULL);
		}
	}

	if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED && wasapi.client) {
		UINT32 aligned_frames = 0;
		hr = IAudioClient_GetBufferSize(wasapi.client, &aligned_frames);
		if (SUCCEEDED(hr) && aligned_frames > 0) {
			req_period = (REFERENCE_TIME)((10000000.0 * aligned_frames / sample_rate) + 0.5);
			LOG_DEBUG("realigning WASAPI Exclusive buffer to %u frames (%lld 100ns)",
			          aligned_frames, (long long)req_period);
			IAudioClient_Release(wasapi.client);
			wasapi.client = NULL;
			hr = IMMDevice_Activate(wasapi.device, &SL_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&wasapi.client);
			if (SUCCEEDED(hr) && wasapi.client) {
				hr = IAudioClient_Initialize(wasapi.client, AUDCLNT_SHAREMODE_EXCLUSIVE, stream_flags,
				                             req_period, req_period, (WAVEFORMATEX *)&wf, NULL);
			}
		}
	}

	if (FAILED(hr) || !wasapi.client) {
		LOG_ERROR("IAudioClient::Initialize failed on '%s' (rate=%u ch=%u bitstream=%d fmt=%s): 0x%08lx",
		          wasapi.active_name, sample_rate, target_channels, is_bitstream, fmt_desc, (unsigned long)hr);
		wasapi_close();
		return -1;
	}

	wasapi.event = CreateEventA(NULL, FALSE, FALSE, NULL);
	if (!wasapi.event) {
		LOG_ERROR("CreateEvent failed: %lu", (unsigned long)GetLastError());
		wasapi_close();
		return -1;
	}

	hr = IAudioClient_SetEventHandle(wasapi.client, wasapi.event);
	if (FAILED(hr)) {
		LOG_ERROR("IAudioClient::SetEventHandle failed: 0x%08lx", (unsigned long)hr);
		wasapi_close();
		return -1;
	}

	hr = IAudioClient_GetBufferSize(wasapi.client, &wasapi.buffer_frames);
	if (FAILED(hr) || wasapi.buffer_frames == 0) {
		LOG_ERROR("IAudioClient::GetBufferSize failed: 0x%08lx", (unsigned long)hr);
		wasapi_close();
		return -1;
	}

	hr = IAudioClient_GetService(wasapi.client, &SL_IID_IAudioRenderClient, (void **)&wasapi.render);
	if (FAILED(hr) || !wasapi.render) {
		LOG_ERROR("IAudioClient::GetService(IAudioRenderClient) failed: 0x%08lx", (unsigned long)hr);
		wasapi_close();
		return -1;
	}

	output.format = pack_fmt;
	wasapi.hw_frame_bytes = wf.FormatExt.Format.nBlockAlign;
	wasapi_update_chmap(target_channels, is_bitstream);
	output.start_frames = wasapi.buffer_frames * 2;

	// Prime the initial DMA buffer with silence before starting hardware clock
	BYTE *pData = NULL;
	if (SUCCEEDED(IAudioRenderClient_GetBuffer(wasapi.render, wasapi.buffer_frames, &pData))) {
		if (pData) {
			memset(pData, 0, (size_t)wasapi.buffer_frames * wasapi.hw_frame_bytes);
		}
		IAudioRenderClient_ReleaseBuffer(wasapi.render, wasapi.buffer_frames, AUDCLNT_BUFFERFLAGS_SILENT);
	}

	hr = IAudioClient_Start(wasapi.client);
	if (FAILED(hr)) {
		LOG_ERROR("IAudioClient::Start failed: 0x%08lx", (unsigned long)hr);
		wasapi_close();
		return -1;
	}

	wasapi.rate = sample_rate;
	wasapi.channels = target_channels;
	wasapi.is_bitstream = is_bitstream;
	wasapi.bitstream_format = bfmt;
#if DSD
	wasapi.outfmt = output.outfmt;
#endif

	LOG_INFO("opened WASAPI Exclusive '%s' fmt=%s rate=%u ch=%u mask=0x%lx cbSize=%u buf_frames=%u (%u ms)",
	         wasapi.active_name, fmt_desc, sample_rate, target_channels,
	         (unsigned long)wf.FormatExt.dwChannelMask, (unsigned)wf.FormatExt.Format.cbSize,
	         (unsigned)wasapi.buffer_frames, (unsigned)(wasapi.buffer_frames * 1000 / sample_rate));

	return 0;
}

static int _write_frames(frames_t out_frames, bool silence, s32_t gainL, s32_t gainR, u8_t flags,
                         s32_t cross_gain_in, s32_t cross_gain_out, s32_t **cross_ptr) {
	// Abort immediately if _output_frames switched stream format mid-buffer so output_thread can reopen WASAPI cleanly
	if (output.current_sample_rate != wasapi.rate ||
	    output.out_channels != wasapi.channels ||
	    output.is_bitstream != wasapi.is_bitstream ||
	    output.bitstream_format != wasapi.bitstream_format
#if DSD
	    || output.outfmt != wasapi.outfmt
#endif
	   ) {
		return 0;
	}

	if (out_frames > wasapi.frames_left) {
		out_frames = wasapi.frames_left;
	}
	if (out_frames == 0 || !wasapi.dst_ptr) {
		return 0;
	}

	if (!silence) {
		if (output.fade == FADE_ACTIVE && output.fade_dir == FADE_CROSS && *cross_ptr) {
			_apply_cross(outputbuf, out_frames, cross_gain_in, cross_gain_out, cross_ptr);
		}
	}

	s32_t *inputptr = (s32_t *)(void *)(silence ? silencebuf : outputbuf->readp);

	IF_DSD(
		if (output.outfmt != PCM) {
			if (silence) {
				inputptr = (s32_t *)(void *)silencebuf_dsd;
			}
			if (output.outfmt == DOP || output.outfmt == DOP_S24_LE || output.outfmt == DOP_S24_3LE)
				update_dop((u32_t *)inputptr, out_frames, output.invert && !silence);
			else if (output.invert && !silence)
				dsd_invert((u32_t *)inputptr, out_frames);
		}
	)

	_scale_and_pack_frames(wasapi.dst_ptr, inputptr, out_frames, gainL, gainR, flags, output.format);

	wasapi.dst_ptr += (size_t)out_frames * wasapi.hw_frame_bytes;
	wasapi.frames_left -= out_frames;

	return (int)out_frames;
}

static DWORD WINAPI output_thread(LPVOID arg) {
	bool need_uninit = false;
	com_init_thread(&need_uninit);

	DWORD mmcss_task_idx = 0;
	HANDLE mmcss_handle = AvSetMmThreadCharacteristicsA("Pro Audio", &mmcss_task_idx);
	if (!mmcss_handle) {
		LOG_DEBUG("AvSetMmThreadCharacteristics('Pro Audio') unavailable: %lu", (unsigned long)GetLastError());
	}

	IMMDeviceEnumerator *enumerator = create_enumerator();
	bool output_off = (output.state == OUTPUT_OFF);
	bool probe_device = (arg != NULL);
	unsigned wait_timeouts = 0;

	while (running) {
		while (output_off) {
			usleep(100000);
			LOCK;
			output_off = (output.state == OUTPUT_OFF);
			UNLOCK;
			if (!running) goto out;
		}

		if (!enumerator) {
			enumerator = create_enumerator();
			if (!enumerator) {
				sleep(2);
				continue;
			}
		}

		if (probe_device) {
			while (running && !wasapi_device_present(enumerator, output.device)) {
				LOG_DEBUG("waiting for WASAPI device '%s' to return", output.device);
				sleep(3);
			}
			if (!running) break;
			probe_device = false;
		}

		bool need_reopen = (!wasapi.client ||
		                    wasapi.rate != output.current_sample_rate ||
		                    wasapi.channels != output.out_channels ||
		                    wasapi.is_bitstream != output.is_bitstream ||
		                    wasapi.bitstream_format != output.bitstream_format
#if DSD
		                    || wasapi.outfmt != output.outfmt
#endif
		                   );

		if (need_reopen) {
			LOCK;
			if (output.state == OUTPUT_OFF) {
				output_off = true;
				UNLOCK;
				continue;
			}
			int err = wasapi_open(enumerator, output.device, output.current_sample_rate);
			if (err != 0) {
				output.error_opening = true;
				UNLOCK;
				sleep(3);
				continue;
			}
			output.error_opening = false;
			wait_timeouts = 0;
			UNLOCK;
		}

		DWORD wait_res = WaitForSingleObject(wasapi.event, 500);
		if (!running) break;

		if (wait_res == WAIT_TIMEOUT) {
			if (++wait_timeouts >= 6) {
				LOG_WARN("WASAPI event wait timed out repeatedly on '%s', reopening endpoint", wasapi.active_name);
				LOCK;
				wasapi_close();
				UNLOCK;
				wait_timeouts = 0;
			}
			continue;
		} else if (wait_res != WAIT_OBJECT_0) {
			LOG_WARN("WASAPI WaitForSingleObject error: %lu", (unsigned long)wait_res);
			LOCK;
			wasapi_close();
			UNLOCK;
			usleep(50000);
			continue;
		}
		wait_timeouts = 0;

		LOCK;

		if (output.state == OUTPUT_OFF) {
			LOG_INFO("disabling WASAPI output");
			wasapi_close();
			output_off = true;
			vis_stop();
			UNLOCK;
			continue;
		}

		if (!wasapi.client ||
		    wasapi.rate != output.current_sample_rate ||
		    wasapi.channels != output.out_channels ||
		    wasapi.is_bitstream != output.is_bitstream ||
		    wasapi.bitstream_format != output.bitstream_format
#if DSD
		    || wasapi.outfmt != output.outfmt
#endif
		   ) {
			UNLOCK;
			continue;
		}

		BYTE *pData = NULL;
		HRESULT hr = IAudioRenderClient_GetBuffer(wasapi.render, wasapi.buffer_frames, &pData);
		if (FAILED(hr)) {
			if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
				LOG_INFO("WASAPI endpoint '%s' invalidated (HDMI handshake/AVR power state), waiting for device", wasapi.active_name);
				wasapi_close();
				probe_device = true;
			} else {
				LOG_WARN("IAudioRenderClient::GetBuffer failed: 0x%08lx, reopening", (unsigned long)hr);
				wasapi_close();
			}
			UNLOCK;
			continue;
		}

		output.device_frames = wasapi.buffer_frames;
		output.updated = gettime_ms();
		output.frames_played_dmp = output.frames_played;

		wasapi.dst_ptr = (u8_t *)pData;
		wasapi.frames_left = wasapi.buffer_frames;

		while (wasapi.frames_left > 0) {
			frames_t wrote = _output_frames(wasapi.frames_left);
			if (wrote == 0) break;
		}

		if (wasapi.frames_left > 0 && wasapi.dst_ptr) {
			memset(wasapi.dst_ptr, 0, (size_t)wasapi.frames_left * wasapi.hw_frame_bytes);
		}

		wasapi.dst_ptr = NULL;
		wasapi.frames_left = 0;

		hr = IAudioRenderClient_ReleaseBuffer(wasapi.render, wasapi.buffer_frames, 0);
		if (FAILED(hr)) {
			LOG_WARN("IAudioRenderClient::ReleaseBuffer failed: 0x%08lx", (unsigned long)hr);
			if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
				probe_device = true;
			}
			wasapi_close();
		}

		UNLOCK;
	}

out:
	LOCK;
	wasapi_close();
	UNLOCK;

	if (enumerator) IMMDeviceEnumerator_Release(enumerator);
	if (mmcss_handle) AvRevertMmThreadCharacteristics(mmcss_handle);
	if (need_uninit) CoUninitialize();
	return 0;
}

void output_init_wasapi(log_level level, const char *device, unsigned output_buf_size, char *params,
                        unsigned rates[], unsigned rate_delay, unsigned idle) {
	unsigned wasapi_buffer = WASAPI_BUFFER_TIME;
	char *wasapi_sample_fmt = NULL;

	char *b = next_param(params, ':');
	char *f = next_param(NULL, ':');

	if (b) wasapi_buffer = (unsigned)atoi(b);
	if (f) wasapi_sample_fmt = f;
	if (wasapi_buffer == 0) wasapi_buffer = WASAPI_BUFFER_TIME;

	loglevel = level;
	LOG_INFO("init WASAPI Exclusive output");

	memset(&output, 0, sizeof(output));
	memset(&wasapi, 0, sizeof(wasapi));

	if (wasapi_sample_fmt) {
		if (!strcmp(wasapi_sample_fmt, "32"))        wasapi.configured_fmt = WASAPI_FMT_32;
		else if (!strcmp(wasapi_sample_fmt, "24"))   wasapi.configured_fmt = WASAPI_FMT_24_IN_32;
		else if (!strcmp(wasapi_sample_fmt, "24_3")) wasapi.configured_fmt = WASAPI_FMT_24_3;
		else if (!strcmp(wasapi_sample_fmt, "16"))   wasapi.configured_fmt = WASAPI_FMT_16;
	}

	output.format = S32_LE;
	output.buffer = wasapi_buffer;
	output.start_frames = 0;
	output.write_cb = &_write_frames;
	output.rate_delay = rate_delay;

	LOG_INFO("requested WASAPI buffer: %u ms format: %s", output.buffer,
	         wasapi_sample_fmt ? wasapi_sample_fmt : "auto");

	output_init_common(level, device, output_buf_size, rates, idle);

	running = true;
	thread = CreateThread(NULL, OUTPUT_THREAD_STACK_SIZE, output_thread, rates[0] ? (LPVOID)"probe" : NULL, 0, NULL);
	if (!thread) {
		LOG_ERROR("failed to create WASAPI output thread: %lu", (unsigned long)GetLastError());
		exit(1);
	}
}

void output_close_wasapi(void) {
	LOG_INFO("close WASAPI output");

	LOCK;
	running = false;
	if (wasapi.event) {
		SetEvent(wasapi.event);
	}
	UNLOCK;

	if (thread) {
		WaitForSingleObject(thread, 3000);
		CloseHandle(thread);
		thread = NULL;
	}

	output_close_common();
}

#endif // WASAPI
