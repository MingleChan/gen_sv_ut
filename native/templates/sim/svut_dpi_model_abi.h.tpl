#ifndef SVUT_DPI_MODEL_ABI_V1_H
#define SVUT_DPI_MODEL_ABI_V1_H
#include <stdint.h>
#include <stddef.h>
/* Stable public plugin C ABI (native little-endian x86-64 on declared OS).
 * The plugin owns its instance memory; the adapter NEVER frees it directly.
 * Return 0 on success. Nonzero is a model/tool error, not a DUT mismatch.
 * Plugin callbacks MUST catch all exceptions internally. Nothing across this
 * boundary may contain an STL object, exception, allocator or C++ reference.
 * Each word covers bits [32*i+31:32*i], word zero holds the least significant
 * bits. Within each bit aval/bval: 00=0, 10=1, 11=X, 01=Z. In the last
 * partial word, unused aval AND bval bits MUST be zero. Widths are exact.
 * flags==0 in v1; unsupported feature flags are rejected, not ignored.
 * `signature` is a NUL-terminated ASCII contract identity (1..128 chars).
 * create() returns a distinct non-null opaque model instance. reset() must
 * restore it to its documented initial state, without affecting any peer.
 * step() executes exactly once per physically accepted input transaction.
 * destroy() returns status and relinquishes that model instance.
 */
#if defined(_WIN32)
#define SVUT_DPI_EXPORT __declspec(dllexport)
#define SVUT_DPI_CALL __cdecl
#else
#define SVUT_DPI_EXPORT __attribute__((visibility("default")))
#define SVUT_DPI_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define SVUT_DPI_ABI_VERSION 1u
#define SVUT_DPI_WORD_BITS 32u
typedef struct svut_dpi_word_v1 {uint32_t aval,bval;} svut_dpi_word_v1;
typedef struct svut_dpi_model_v1 {
    uint32_t struct_size,abi_version,word_bits,flags,input_bits,output_bits;
    const char* signature;
    int32_t (SVUT_DPI_CALL *create)(void** instance);
    int32_t (SVUT_DPI_CALL *reset)(void* instance);
    int32_t (SVUT_DPI_CALL *step)(void* instance,uint32_t input_bits,const svut_dpi_word_v1* input,
                                 uint32_t output_bits,svut_dpi_word_v1* output);
    int32_t (SVUT_DPI_CALL *destroy)(void* instance);
} svut_dpi_model_v1;
typedef const svut_dpi_model_v1* (SVUT_DPI_CALL *svut_dpi_query_v1_fn)(void);
const svut_dpi_model_v1* SVUT_DPI_CALL svut_dpi_query_v1(void);
#ifdef __cplusplus
}
#endif
#endif
