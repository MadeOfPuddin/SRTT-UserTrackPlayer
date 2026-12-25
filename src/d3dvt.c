/* d3dvt.c -- D3D11 vtable slots, taken from the SDK's C interface definitions (d3dhook.cpp) */
#define CINTERFACE
#include <stddef.h>
#include <d3d11.h>

const int VT_DEVICE_CREATETEXTURE2D = offsetof(ID3D11DeviceVtbl, CreateTexture2D) / sizeof(void*);
const int VT_CONTEXT_UPDATESUBRESOURCE = offsetof(ID3D11DeviceContextVtbl, UpdateSubresource) / sizeof(void*);
const int VT_CONTEXT_OMSETRENDERTARGETS = offsetof(ID3D11DeviceContextVtbl, OMSetRenderTargets) / sizeof(void*);
const int VT_CONTEXT_DRAWINDEXED = offsetof(ID3D11DeviceContextVtbl, DrawIndexed) / sizeof(void*);
const int VT_CONTEXT_DRAW = offsetof(ID3D11DeviceContextVtbl, Draw) / sizeof(void*);
const int VT_CONTEXT_CLEARRENDERTARGETVIEW = offsetof(ID3D11DeviceContextVtbl, ClearRenderTargetView) / sizeof(void*);
const int VT_CONTEXT_EXECUTECOMMANDLIST = offsetof(ID3D11DeviceContextVtbl, ExecuteCommandList) / sizeof(void*);
