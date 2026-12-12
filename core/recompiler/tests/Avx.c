#include <immintrin.h>
#include <stddef.h>
#include <stdint.h>

static uint64_t Fold256(__m256i value) {
    const __m128i folded = _mm_xor_si128(_mm256_castsi256_si128(value), _mm256_extracti128_si256(value, 1));
    return (uint64_t)_mm_cvtsi128_si64(folded) ^ (uint64_t)_mm_extract_epi64(folded, 1);
}

uint64_t rx_avx_saxpy(uint64_t a, uint64_t b, uint64_t c) {
    float* x = (float*)a;
    float* y = x + 1024;
    const float scale = (float)(int32_t)(b % 1000) / 8.0f;
    const size_t count = 512 + (size_t)(c % 64);
    for (size_t index = 0; index < count; ++index) y[index] = scale * x[index] + y[index];
    return count;
}

uint64_t rx_avx_int(uint64_t a, uint64_t b, uint64_t c) {
    int32_t* left = (int32_t*)a;
    int32_t* right = left + 2048;
    int32_t* out = right + 2048;
    const size_t count = 512 + (size_t)(b % 128);
    for (size_t index = 0; index < count; ++index) {
        const int32_t sum = left[index] + right[index];
        const int32_t product = left[index] * (int32_t)c;
        out[index] = (sum > product ? sum : product) - (right[index] >> 3) + (int32_t)((uint32_t)left[index] >> (index & 7));
    }
    int64_t total = 0;
    for (size_t index = 0; index < count; ++index) total += out[index];
    return (uint64_t)total;
}

uint64_t rx_avx_bytes(uint64_t a, uint64_t b, uint64_t c) {
    uint8_t* left = (uint8_t*)a;
    uint8_t* right = left + 8192;
    uint8_t* out = right + 8192;
    const uint8_t key = (uint8_t)c;
    const size_t count = 4096 + (size_t)(b % 512);
    size_t matches = 0;
    for (size_t index = 0; index < count; ++index) {
        const unsigned sum = (unsigned)left[index] + right[index];
        const uint8_t saturated = sum > 255 ? 255 : (uint8_t)sum;
        const uint8_t average = (uint8_t)((left[index] + right[index] + 1) >> 1);
        out[index] = (uint8_t)(saturated ^ average ^ (left[index] < right[index] ? left[index] : right[index]));
        matches += left[index] == key;
    }
    return matches;
}

uint64_t rx_avx_double(uint64_t a, uint64_t b, uint64_t c) {
    const float* values = (const float*)a;
    double* out = (double*)(values + 4096);
    const size_t count = 512 + (size_t)(b % 32);
    const double scale = (double)(c % 1000) / 128.0;
    for (size_t index = 0; index < count; ++index) out[index] = (double)values[index] * scale + (double)values[index + 1];
    double total = 0;
    for (size_t index = 0; index < count; ++index) total += out[index];
    uint64_t bits;
    __builtin_memcpy(&bits, &total, sizeof(bits));
    return bits;
}

uint64_t rx_avx_convert(uint64_t a, uint64_t b, uint64_t c) {
    int32_t* integers = (int32_t*)a;
    float* floats = (float*)(integers + 4096);
    int32_t* back = integers + 8192;
    int64_t* wide = (int64_t*)(integers + 12288);
    const size_t count = 1024 + (size_t)(b % 64);
    const float scale = 1.0f + (float)(c % 16);
    for (size_t index = 0; index < count; ++index) floats[index] = (float)(integers[index] >> 8) * scale;
    for (size_t index = 0; index < count; ++index) back[index] = (int32_t)(floats[index] / (scale * 2.0f));
    for (size_t index = 0; index < 512; ++index) wide[index] = (int64_t)(int16_t)integers[index] * 3;
    int64_t total = 0;
    for (size_t index = 0; index < count; ++index) total += back[index];
    return (uint64_t)total;
}

uint64_t rx_avx_shuffles(uint64_t a, uint64_t b, uint64_t c) {
    const __m256i* data = (const __m256i*)a;
    __m256i x = _mm256_loadu_si256(data);
    __m256i y = _mm256_loadu_si256(data + 1);
    const __m256i index = _mm256_and_si256(_mm256_loadu_si256(data + 2), _mm256_set1_epi32(7));
    __m256i acc = _mm256_setzero_si256();
    acc = _mm256_xor_si256(acc, _mm256_permutevar8x32_epi32(x, index));
    acc = _mm256_add_epi32(acc, _mm256_permute4x64_epi64(y, 0x4E ^ (int)(0)));
    acc = _mm256_xor_si256(acc, _mm256_permute2x128_si256(x, y, 0x21));
    acc = _mm256_add_epi64(acc, _mm256_permute2x128_si256(x, y, 0x83));
    acc = _mm256_xor_si256(acc, _mm256_shuffle_epi8(x, _mm256_and_si256(y, _mm256_set1_epi8((char)0x8F))));
    acc = _mm256_add_epi16(acc, _mm256_alignr_epi8(x, y, 5));
    acc = _mm256_xor_si256(acc, _mm256_unpacklo_epi16(x, y));
    acc = _mm256_add_epi8(acc, _mm256_unpackhi_epi8(x, y));
    acc = _mm256_xor_si256(acc, _mm256_shuffle_epi32(y, 0x1B));
    acc = _mm256_add_epi32(acc, _mm256_blend_epi32(x, y, 0xA5));
    acc = _mm256_xor_si256(acc, _mm256_blendv_epi8(x, y, index));
    acc = _mm256_add_epi16(acc, _mm256_packs_epi32(x, y));
    acc = _mm256_xor_si256(acc, _mm256_packus_epi16(y, x));
    acc = _mm256_add_epi32(acc, ((c & 1) ? _mm256_inserti128_si256(x, _mm256_castsi256_si128(y), 1) : _mm256_inserti128_si256(x, _mm256_castsi256_si128(y), 0)));
    acc = _mm256_xor_si256(acc, _mm256_castps_si256(_mm256_permute_ps(_mm256_castsi256_ps(x), 0x9C)));
    acc = _mm256_add_epi32(acc, _mm256_castps_si256(_mm256_permutevar_ps(_mm256_castsi256_ps(y), index)));
    acc = _mm256_xor_si256(acc, _mm256_castpd_si256(_mm256_permute_pd(_mm256_castsi256_pd(x), 0x6)));
    acc = _mm256_add_epi64(acc, _mm256_castpd_si256(_mm256_shuffle_pd(_mm256_castsi256_pd(x), _mm256_castsi256_pd(y), 0x5)));
    acc = _mm256_xor_si256(acc, _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(x), _mm256_castsi256_ps(y), 0xD8)));
    acc = _mm256_add_epi32(acc, _mm256_castps_si256(_mm256_moveldup_ps(_mm256_castsi256_ps(y))));
    acc = _mm256_xor_si256(acc, _mm256_castpd_si256(_mm256_movedup_pd(_mm256_castsi256_pd(x))));
    acc = _mm256_add_epi32(acc, _mm256_broadcastd_epi32(_mm256_castsi256_si128(y)));
    acc = _mm256_xor_si256(acc, _mm256_broadcastb_epi8(_mm_cvtsi64_si128((long long)b)));
    acc = _mm256_add_epi64(acc, _mm256_broadcastsi128_si256(_mm256_extracti128_si256(x, 1)));
    acc = _mm256_xor_si256(acc, _mm256_castps_si256(_mm256_broadcast_ss((const float*)a + (c % 8))));
    return Fold256(acc) ^ (uint64_t)_mm256_movemask_epi8(acc) ^ ((uint64_t)_mm256_movemask_ps(_mm256_castsi256_ps(x)) << 40);
}

uint64_t rx_avx_integer_ops(uint64_t a, uint64_t b, uint64_t c) {
    const __m256i* data = (const __m256i*)a;
    const __m256i x = _mm256_loadu_si256(data);
    const __m256i y = _mm256_loadu_si256(data + 1);
    const __m256i counts = _mm256_and_si256(_mm256_loadu_si256(data + 2), _mm256_set1_epi32(63));
    __m256i acc = _mm256_set1_epi64x((long long)b);
    acc = _mm256_add_epi32(acc, _mm256_sllv_epi32(x, counts));
    acc = _mm256_xor_si256(acc, _mm256_srlv_epi32(y, counts));
    acc = _mm256_add_epi32(acc, _mm256_srav_epi32(x, counts));
    acc = _mm256_xor_si256(acc, _mm256_sllv_epi64(y, counts));
    acc = _mm256_add_epi64(acc, _mm256_srlv_epi64(x, counts));
    acc = _mm256_xor_si256(acc, _mm256_slli_epi16(x, (int)(3)));
    acc = _mm256_add_epi32(acc, _mm256_srai_epi32(y, 7));
    acc = _mm256_xor_si256(acc, _mm256_sll_epi64(x, _mm_cvtsi64_si128((long long)(c % 70))));
    acc = _mm256_add_epi16(acc, _mm256_mulhi_epi16(x, y));
    acc = _mm256_xor_si256(acc, _mm256_mullo_epi32(x, y));
    acc = _mm256_add_epi64(acc, _mm256_mul_epu32(x, y));
    acc = _mm256_xor_si256(acc, _mm256_mul_epi32(x, y));
    acc = _mm256_add_epi32(acc, _mm256_madd_epi16(x, y));
    acc = _mm256_xor_si256(acc, _mm256_maddubs_epi16(x, y));
    acc = _mm256_add_epi16(acc, _mm256_mulhrs_epi16(x, y));
    acc = _mm256_xor_si256(acc, _mm256_sad_epu8(x, y));
    acc = _mm256_add_epi8(acc, _mm256_sign_epi8(x, y));
    acc = _mm256_xor_si256(acc, _mm256_abs_epi16(y));
    acc = _mm256_add_epi16(acc, _mm256_hadd_epi16(x, y));
    acc = _mm256_xor_si256(acc, _mm256_hsubs_epi16(x, y));
    acc = _mm256_add_epi32(acc, _mm256_hadds_epi16(y, x));
    acc = _mm256_xor_si256(acc, _mm256_cmpgt_epi64(x, y));
    acc = _mm256_add_epi8(acc, _mm256_cmpeq_epi8(_mm256_and_si256(x, _mm256_set1_epi8(3)), _mm256_and_si256(y, _mm256_set1_epi8(3))));
    acc = _mm256_xor_si256(acc, _mm256_max_epu16(x, y));
    acc = _mm256_add_epi32(acc, _mm256_min_epi32(x, y));
    acc = _mm256_xor_si256(acc, _mm256_adds_epu8(x, y));
    acc = _mm256_add_epi16(acc, _mm256_subs_epi16(x, y));
    acc = _mm256_xor_si256(acc, _mm256_cvtepu8_epi32(_mm256_castsi256_si128(x)));
    acc = _mm256_add_epi64(acc, _mm256_cvtepi16_epi64(_mm256_castsi256_si128(y)));
    acc = _mm256_xor_si256(acc, _mm256_cvtepi8_epi16(_mm256_castsi256_si128(y)));
    acc = _mm256_add_epi64(acc, _mm256_cvtepu32_epi64(_mm256_castsi256_si128(x)));
    acc = _mm256_xor_si256(acc, _mm256_andnot_si256(x, y));
    acc = _mm256_add_epi8(acc, _mm256_avg_epu8(x, y));
    const int zero = _mm256_testz_si256(x, _mm256_set1_epi32(1 << (c % 32)));
    const int carry = _mm256_testc_si256(x, y);
    return Fold256(acc) ^ ((uint64_t)zero << 63) ^ ((uint64_t)carry << 62) ^ (uint64_t)_mm256_extract_epi16(acc, 11);
}

uint64_t rx_avx_float_ops(uint64_t a, uint64_t b, uint64_t c) {
    const float* data = (const float*)a;
    const __m256 x = _mm256_loadu_ps(data);
    const __m256 y = _mm256_loadu_ps(data + 8);
    const __m256 z = _mm256_loadu_ps(data + 16);
    __m256 acc = _mm256_set1_ps((float)(int32_t)(b % 1000) / 16.0f);
    acc = _mm256_add_ps(acc, _mm256_fmadd_ps(x, y, z));
    acc = _mm256_sub_ps(acc, _mm256_fmsub_ps(y, z, acc));
    acc = _mm256_add_ps(acc, _mm256_fnmadd_ps(z, x, y));
    acc = _mm256_add_ps(acc, _mm256_fnmsub_ps(x, x, z));
    acc = _mm256_add_ps(acc, _mm256_fmaddsub_ps(x, y, acc));
    acc = _mm256_add_ps(acc, _mm256_fmsubadd_ps(acc, z, y));
    acc = _mm256_max_ps(acc, _mm256_min_ps(x, y));
    acc = _mm256_add_ps(acc, _mm256_sqrt_ps(_mm256_andnot_ps(_mm256_set1_ps(-0.0f), z)));
    acc = _mm256_add_ps(acc, _mm256_hadd_ps(x, y));
    acc = _mm256_add_ps(acc, _mm256_addsub_ps(x, z));
    acc = _mm256_add_ps(acc, _mm256_round_ps(y, _MM_FROUND_TO_NEG_INF | _MM_FROUND_NO_EXC));
    acc = _mm256_add_ps(acc, _mm256_dp_ps(x, z, 0xF1));
    acc = _mm256_blendv_ps(acc, x, _mm256_cmp_ps(y, z, _CMP_LT_OQ));
    acc = _mm256_add_ps(acc, _mm256_blend_ps(y, z, 0x5A));
    acc = _mm256_add_ps(acc, _mm256_cvtepi32_ps(_mm256_cvttps_epi32(y)));
    acc = _mm256_div_ps(acc, _mm256_set1_ps(3.0f));
    const __m256d wide = _mm256_cvtps_pd(_mm256_castps256_ps128(acc));
    const __m256d other = _mm256_fmadd_pd(wide, _mm256_cvtps_pd(_mm256_extractf128_ps(y, 1)), _mm256_set1_pd((double)(c % 100)));
    const __m128 narrow = _mm256_cvtpd_ps(_mm256_add_pd(wide, other));
    const __m128i rounded = _mm256_cvtpd_epi32(other);
    const __m256i bits = _mm256_castps_si256(acc);
    const double scalar = _mm_cvtsd_f64(_mm_fmadd_sd(_mm_set_sd((double)b), _mm256_castpd256_pd128(other), _mm_set_sd(0.25)));
    const float single = _mm_cvtss_f32(_mm_fnmadd_ss(_mm_set_ss(data[3]), _mm_set_ss(data[5]), _mm_set_ss(data[7])));
    uint64_t scalarBits;
    __builtin_memcpy(&scalarBits, &scalar, sizeof(scalarBits));
    uint32_t singleBits;
    __builtin_memcpy(&singleBits, &single, sizeof(singleBits));
    return Fold256(bits) ^ (uint64_t)_mm_cvtsi128_si64(_mm_castps_si128(narrow)) ^ ((uint64_t)_mm_cvtsi128_si32(rounded) << 17) ^ scalarBits ^ singleBits ^
        (uint64_t)_mm256_movemask_pd(other) ^ ((uint64_t)_mm256_testz_ps(x, y) << 9);
}

uint64_t rx_avx_masked(uint64_t a, uint64_t b, uint64_t c) {
    int32_t* data = (int32_t*)a;
    const __m256i mask = _mm256_cmpgt_epi32(_mm256_loadu_si256((const __m256i*)(data + 64)), _mm256_set1_epi32((int)(b % 2000) - 1000));
    const __m256i loaded = _mm256_maskload_epi32(data, mask);
    const __m256 floats = _mm256_maskload_ps((const float*)(data + 8), mask);
    const __m128i small = _mm_maskload_epi64((const long long*)(data + 16), _mm256_castsi256_si128(mask));
    _mm256_maskstore_epi32(data + 32, mask, _mm256_add_epi32(loaded, _mm256_set1_epi32((int)c)));
    _mm256_maskstore_pd((double*)(data + 48), mask, _mm256_set1_pd((double)b));
    return Fold256(loaded) ^ Fold256(_mm256_castps_si256(floats)) ^ (uint64_t)_mm_cvtsi128_si64(small);
}

uint64_t rx_avx_halves(uint64_t a, uint64_t b, uint64_t c) {
    uint16_t* halves = (uint16_t*)a;
    const __m256 floats = _mm256_cvtph_ps(_mm_loadu_si128((const __m128i*)halves));
    const __m256 scaled = _mm256_mul_ps(_mm256_loadu_ps((const float*)(halves + 64)), _mm256_set1_ps((float)(c % 64) / 1024.0f));
    const __m128i nearest = _mm256_cvtps_ph(scaled, _MM_FROUND_TO_NEAREST_INT);
    const __m128i down = _mm256_cvtps_ph(scaled, _MM_FROUND_TO_NEG_INF);
    const __m128i up = _mm256_cvtps_ph(floats, _MM_FROUND_TO_POS_INF);
    const __m128i truncated = _mm_cvtps_ph(_mm256_castps256_ps128(scaled), _MM_FROUND_TO_ZERO);
    _mm_storeu_si128((__m128i*)(halves + 256), nearest);
    _mm_storel_epi64((__m128i*)(halves + 272), truncated);
    const __m128 back = _mm_cvtph_ps(down);
    return Fold256(_mm256_castps_si256(floats)) ^ (uint64_t)_mm_cvtsi128_si64(up) ^ (uint64_t)_mm_extract_epi64(down, 1) ^
        (uint64_t)_mm_cvtsi128_si32(_mm_castps_si128(back)) ^ b;
}

uint64_t rx_avx_bmi(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t result = _andn_u64(a, b);
    result ^= _bextr_u64(a, (unsigned)(c & 0xFF), (unsigned)((c >> 8) & 0xFF));
    result += _blsi_u64(b);
    result ^= _blsmsk_u64(a);
    result += _blsr_u64(c);
    result ^= _bzhi_u64(a, (unsigned)(b & 0xFF));
    result += _pdep_u64(a, b);
    result ^= _pext_u64(c, b);
    unsigned long long high;
    result += _mulx_u64(a, b, &high);
    result ^= high;
    result += (a << (c & 63)) ^ (b >> (a & 63)) ^ (uint64_t)((int64_t)c >> (b & 63));
    result ^= (a >> 13) | (a << 51);
    const uint32_t narrow = (uint32_t)a;
    result += _andn_u32(narrow, (uint32_t)b) ^ _bzhi_u32((uint32_t)c, (unsigned)(a & 0x3F)) ^ _pdep_u32(narrow, (uint32_t)c) ^ _blsr_u32((uint32_t)b);
    result += _tzcnt_u64(a) + _lzcnt_u64(b) * 64;
    return result;
}

uint64_t rx_avx_bmi_flags(uint64_t a, uint64_t b, uint64_t c) {
    uint64_t result = 0;
    if (_blsr_u64(a) == 0) result |= 1;
    if (_andn_u64(a, b) == 0) result |= 2;
    if ((int64_t)_bzhi_u64(c, (unsigned)(a & 0x7F)) < 0) result |= 4;
    if (_blsi_u64(b) != 0) result |= 8;
    if (_bextr_u64(b, (unsigned)(a & 0x3F), 4) == 0) result |= 16;
    return result;
}
