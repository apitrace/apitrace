##########################################################################
#
# Copyright 2011 Jose Fonseca
# Copyright 2020 Joshua Ashton for Valve Software
# All Rights Reserved.
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
##########################################################################/


"""D3D retracer generator."""


import sys
from dllretrace import DllRetracer as Retracer
import specs.dxgi
from specs import stdapi
from specs.stdapi import API
from specs.winapi import LPCSTR
from specs.dxgi import dxgi
from specs.d3d10 import d3d10, d3d10_1
from specs.d3d11 import d3d11
from specs import d3d12
from specs.dcomp import dcomp

def typeArrayOrPointer(arg, type_):
    return (isinstance(arg.type, stdapi.Pointer) and arg.type.type is type_) or \
           (isinstance(arg.type, stdapi.Pointer) and isinstance(arg.type.type, stdapi.Const) and arg.type.type.type is type_) or \
           (isinstance(arg.type, stdapi.Array) and arg.type.type is type_) or \
           (isinstance(arg.type, stdapi.Array) and isinstance(arg.type.type, stdapi.Const) and arg.type.type.type is type_)

class D3DRetracer(Retracer):

    def retraceApi(self, api):
        print('// Swizzling mapping for lock addresses, mapping a (pDeviceContext, pResource, Subresource) -> void *')
        print('typedef std::pair< IUnknown *, UINT > SubresourceKey;')
        print('static std::map< IUnknown *, std::map< SubresourceKey, void * > > g_Maps;')
        print('struct _D3D12_MAP_REPLAY_DESC { uint32_t RefCount = 0; void* pData = nullptr; };')
        print('static std::map< IUnknown *, std::map<UINT, _D3D12_MAP_REPLAY_DESC> > g_MapsD3D12;')
        print()
        self.table_name = 'd3dretrace::dxgi_callbacks'

        Retracer.retraceApi(self, api)

    createDeviceFunctionNames = [
        "D3D10CreateDevice",
        "D3D10CreateDeviceAndSwapChain",
        "D3D10CreateDevice1",
        "D3D10CreateDeviceAndSwapChain1",
        "D3D11CreateDevice",
        "D3D11CreateDeviceAndSwapChain",
        "D3D12CreateDevice",
    ]

    def invokeFunction(self, function):
        if function.name == 'CreateDXGIFactory2':
            # Toggle DXGI debug layer
            print(r'    if (retrace::debug >= 2) {')
            print(r'        Flags |= DXGI_CREATE_FACTORY_DEBUG;')
            print(r'    } else if (retrace::debug < 0) {')
            print(r'        Flags &= ~DXGI_CREATE_FACTORY_DEBUG;')
            print(r'    }')

        if function.name in self.createDeviceFunctionNames:
            # create windows as necessary
            if 'pSwapChainDesc' in function.argNames():
                print(r'    if (pSwapChainDesc) {')
                print(r'        d3dretrace::createWindowForSwapChain(pSwapChainDesc);')
                print(r'    }')

            # Compensate for the fact we don't trace DXGI object creation
            if function.name.startswith('D3D11CreateDevice'):
                print(r'    if (DriverType == D3D_DRIVER_TYPE_UNKNOWN && !pAdapter) {')
                print(r'        DriverType = D3D_DRIVER_TYPE_HARDWARE;')
                print(r'    }')

            if function.name.startswith('D3D10CreateDevice'):
                # Toggle debugging
                print(r'    if (retrace::debug >= 2) {')
                print(r'        Flags |= D3D10_CREATE_DEVICE_DEBUG;')
                print(r'    } else if (retrace::debug < 0) {')
                print(r'        Flags &= ~D3D10_CREATE_DEVICE_DEBUG;')
                print(r'    }')

                # Force driver
                self.forceDriver('D3D10_DRIVER_TYPE_HARDWARE')

            if function.name.startswith('D3D11CreateDevice'):
                # Toggle debugging
                print(r'    if (retrace::debug >= 2) {')
                print(r'        Flags |= D3D11_CREATE_DEVICE_DEBUG;')
                print(r'    } else if (retrace::debug < 0) {')
                print(r'        Flags &= ~D3D11_CREATE_DEVICE_DEBUG;')
                print(r'    }')
                print(r'    if (IsWindows8OrGreater()) {')
                print(r'        Flags |= D3D11_CREATE_DEVICE_DISABLE_GPU_TIMEOUT;')
                print(r'    }')

                # Force driver
                self.forceDriver('D3D_DRIVER_TYPE_UNKNOWN')

            if function.name.startswith('D3D12CreateDevice'):
                # Toggle debugging
                print(r'    if (retrace::debug >= 2) {')
                print(r'        ID3D12Debug* debugController;')
                print(r'        if (SUCCEEDED(D3D12GetDebugInterface(IID_ID3D12Debug, reinterpret_cast<void**>(&debugController))))')
                print(r'            debugController->EnableDebugLayer();')
                print(r'        else')
                print(r'            retrace::warning(call) << "Direct3D 12.x SDK Debug Layer (d3d12*sdklayers.dll) not available, continuing without debug output\n";')
                print(r'    }')

        Retracer.invokeFunction(self, function)

    def doInvokeFunction(self, function):
        # Currently we don't intercept D3D10CreateDevice for d3d10 traces.
        # So we silently fall back to a native call (equal to --driver=hw).
        if function.name.startswith('D3D10CreateDevice'):
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12) {')
            print(r'        std::cerr << "warning: --driver=d3d11on12 does not intercept %s, falling back to --driver=hw\n";' % (function.name))
            print(r'    }')

        if function.name in ('CreateDXGIFactory', 'CreateDXGIFactory1'):
            print(r'        _result = d3dretrace::createFactory(%s);' % ", ".join(function.argNames()))
        elif function.name == 'D3D11CreateDevice':
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12) {')
            print(r'        _result = d3dretrace::d3d11on12::createDevice(%s);' % ", ".join(function.argNames()))
            print(r'    } else {')
            Retracer.doInvokeFunction(self, function)
            print(r'    }')
        elif function.name == 'D3D11CreateDeviceAndSwapChain':
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12) {')
            print(r'        _result = d3dretrace::d3d11on12::createDeviceAndSwapChain(%s);' % ", ".join(function.argNames()))
            print(r'    } else {')
            Retracer.doInvokeFunction(self, function)
            print(r'    }')
        else:
            Retracer.doInvokeFunction(self, function)

        # Handle missing reference drivers and missing debug layers.
        #
        # While it's possible to detect whether the debug layers are present,
        # by creating a null device, and checking the result.  It's simpler to
        # retry.
        if function.name.startswith('D3D10CreateDevice'):
            print(r'        if (_result == DXGI_ERROR_UNSUPPORTED && DriverType == D3D10_DRIVER_TYPE_REFERENCE) {')
            print(r'            retrace::warning(call) << "reference driver not available, continuing with WARP\n";')
            print(r'            DriverType = D3D10_DRIVER_TYPE_WARP;')
            Retracer.doInvokeFunction(self, function)
            print(r'        }')
            print(r'        if ((_result == E_FAIL || _result == DXGI_ERROR_SDK_COMPONENT_MISSING) && (Flags & D3D10_CREATE_DEVICE_DEBUG)) {')
            print(r'            retrace::warning(call) << "Direct3D 10.x SDK Debug Layer (d3d10sdklayers.dll) not available, continuing without debug output\n";')
            print(r'            Flags &= ~D3D10_CREATE_DEVICE_DEBUG;')
            Retracer.doInvokeFunction(self, function)
            print(r'        }')
        if function.name.startswith('D3D11CreateDevice'):
            print(r'        if (_result == DXGI_ERROR_UNSUPPORTED && DriverType == D3D_DRIVER_TYPE_REFERENCE) {')
            print(r'            retrace::warning(call) << "reference driver not available, continuing with WARP\n";')
            print(r'            DriverType = D3D_DRIVER_TYPE_WARP;')
            print(r'            if (retrace::driver == retrace::DRIVER_D3D11ON12) {')
            print(r'                _result = d3dretrace::d3d11on12::%s(%s);' % ("createDevice" if function.name == 'D3D11CreateDevice' else "createDeviceAndSwapChain", ", ".join(function.argNames())))
            print(r'            } else {')
            Retracer.doInvokeFunction(self, function)
            print(r'            }')
            print(r'        }')
            print(r'        if ((_result == E_FAIL || _result == DXGI_ERROR_SDK_COMPONENT_MISSING) && (Flags & D3D11_CREATE_DEVICE_DEBUG)) {')
            print(r'            retrace::warning(call) << "Direct3D 11.x SDK Debug Layer (d3d11*sdklayers.dll) not available, continuing without debug output\n";')
            print(r'            Flags &= ~D3D11_CREATE_DEVICE_DEBUG;')
            print(r'            if (retrace::driver == retrace::DRIVER_D3D11ON12) {')
            print(r'                _result = d3dretrace::d3d11on12::%s(%s);' % ("createDevice" if function.name == 'D3D11CreateDevice' else "createDeviceAndSwapChain", ", ".join(function.argNames())))
            print(r'            } else {')
            Retracer.doInvokeFunction(self, function)
            print(r'            }')
            print(r'        }')

    def handleFailure(self, interface, methodOrFunction):
        # Catch when device is removed, and report the reason.
        if interface is not None:
            print(r'        if (_result == DXGI_ERROR_DEVICE_REMOVED) {')
            print(r'            d3dretrace::deviceRemoved(call, _this);')
            print(r'        }')

        Retracer.handleFailure(self, interface, methodOrFunction)

    def forceDriver(self, driverType):
        # This can only work when pAdapter is NULL. For non-NULL pAdapter we
        # need to override inside the EnumAdapters call below
        print(r'    ComPtr<IDXGIFactory1> _pFactory;')
        print(r'    ComPtr<IDXGIAdapter> _pAdapter;')
        print(r'    if (pAdapter == nullptr && retrace::driver != retrace::DRIVER_DEFAULT) {')
        print(r'        _result = d3dretrace::createFactory(IID_IDXGIFactory1, &_pFactory);')
        print(r'        assert(SUCCEEDED(_result));')
        print(r'        _result = d3dretrace::createAdapter(_pFactory.Get(), IID_IDXGIAdapter1, &_pAdapter);')
        print(r'        pAdapter = _pAdapter.Get();')
        print(r'        DriverType = %s;' % driverType)
        print(r'        Software = nullptr;')
        print(r'    }')
        print(r'    if (Software) {')
        print(r'        Software = LoadLibraryA("d3d10warp.dll");')
        print(r'        assert(Software != nullptr);')
        print(r'    }')

    def doInvokeInterfaceMethod(self, interface, method):
        if interface.name.startswith('ID3D11VideoDevice') and method.name == 'CreateVideoDecoder':
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12) {')
            print(r'        std::cerr << "warning: --driver=d3d11on12 does not support ID3D11VideoDevice::CreateVideoDecoder. Hardware video decode will corrupt and cause GPU device to remove\n";')
            print(r'    }')

        # A --driver=d3d11on12 wrapped back buffer is backed by a typeless
        # resource (see CDXGISwapChainD3D11On12::GetBuffer), so D3D11 cannot
        # infer a view format for it from a NULL pDesc or pDesc->Format ==
        # DXGI_FORMAT_UNKNOWN. Substitute a concrete default desc using the
        # swapchain's own format in cases of CreateRenderTargetView,
        # CreateShaderResourceView, and CreateUnorderedAccessView. Don't need
        # to handle CreateDepthStencilView since its back buffers are never
        # depth/stencil resources.
        if interface.name.startswith('ID3D11Device') and method.name == 'CreateRenderTargetView':
            print(r'    D3D11_RENDER_TARGET_VIEW_DESC _d3d11on12ViewDesc;')
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12 &&')
            print(r'        (!pDesc || pDesc->Format == DXGI_FORMAT_UNKNOWN)) {')
            print(r'        DXGI_FORMAT _d3d11on12Format;')
            print(r'        if (d3dretrace::d3d11on12::getBackBufferFormat(pResource, &_d3d11on12Format)) {')
            print(r'            if (pDesc) {')
            print(r'                _d3d11on12ViewDesc = *pDesc;')
            print(r'            } else if (d3dretrace::d3d11on12::isBackBufferMultisampled(pResource)) {')
            print(r'                _d3d11on12ViewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;')
            print(r'            } else {')
            print(r'                _d3d11on12ViewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;')
            print(r'                _d3d11on12ViewDesc.Texture2D.MipSlice = 0;')
            print(r'            }')
            print(r'            _d3d11on12ViewDesc.Format = _d3d11on12Format;')
            print(r'            pDesc = &_d3d11on12ViewDesc;')
            print(r'        }')
            print(r'    }')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            return

        if interface.name.startswith('ID3D11Device') and method.name == 'CreateShaderResourceView':
            print(r'    D3D11_SHADER_RESOURCE_VIEW_DESC _d3d11on12ViewDesc;')
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12 &&')
            print(r'        (!pDesc || pDesc->Format == DXGI_FORMAT_UNKNOWN)) {')
            print(r'        DXGI_FORMAT _d3d11on12Format;')
            print(r'        if (d3dretrace::d3d11on12::getBackBufferFormat(pResource, &_d3d11on12Format)) {')
            print(r'            if (pDesc) {')
            print(r'                _d3d11on12ViewDesc = *pDesc;')
            print(r'            } else if (d3dretrace::d3d11on12::isBackBufferMultisampled(pResource)) {')
            print(r'                _d3d11on12ViewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;')
            print(r'            } else {')
            print(r'                _d3d11on12ViewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;')
            print(r'                _d3d11on12ViewDesc.Texture2D.MostDetailedMip = 0;')
            print(r'                _d3d11on12ViewDesc.Texture2D.MipLevels = 1;')
            print(r'            }')
            print(r'            _d3d11on12ViewDesc.Format = _d3d11on12Format;')
            print(r'            pDesc = &_d3d11on12ViewDesc;')
            print(r'        }')
            print(r'    }')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            return

        if interface.name.startswith('ID3D11Device') and method.name == 'CreateUnorderedAccessView':
            print(r'    D3D11_UNORDERED_ACCESS_VIEW_DESC _d3d11on12ViewDesc;')
            print(r'    if (retrace::driver == retrace::DRIVER_D3D11ON12 &&')
            print(r'        (!pDesc || pDesc->Format == DXGI_FORMAT_UNKNOWN)) {')
            print(r'        DXGI_FORMAT _d3d11on12Format;')
            print(r'        if (d3dretrace::d3d11on12::getBackBufferFormat(pResource, &_d3d11on12Format)) {')
            print(r'            if (pDesc) {')
            print(r'                _d3d11on12ViewDesc = *pDesc;')
            print(r'            } else {')
            print(r'                _d3d11on12ViewDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;')
            print(r'                _d3d11on12ViewDesc.Texture2D.MipSlice = 0;')
            print(r'            }')
            print(r'            _d3d11on12ViewDesc.Format = _d3d11on12Format;')
            print(r'            pDesc = &_d3d11on12ViewDesc;')
            print(r'        }')
            print(r'    }')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            return

        # Rule out undocumented IDXGIFactoryDWM interface for now
        isRealFactory = interface.name.startswith('IDXGIFactory') and not interface.name.startswith('IDXGIFactoryDWM')
        if isRealFactory and method.name == 'CreateSwapChain':
            # Intercept CreateSwapChain only if pDevice is actually one of our
            # own wrapped D3D11On12 devices.
            print(r'    IUnknown *_origDevice = pDevice;')
            print(r'    bool _isD3D11On12 = retrace::driver == retrace::DRIVER_D3D11ON12 && d3dretrace::d3d11on12::isDevice(pDevice);')
            print(r'    DXGI_USAGE _d3d11on12AppBufferUsage = 0;')
            print(r'    DXGI_SAMPLE_DESC _d3d11on12AppSampleDesc = {1, 0};')
            print(r'    if (_isD3D11On12) {')
            print(r'        pDevice = d3dretrace::d3d11on12::getCommandQueue(pDevice);')
            print(r'        if (pDesc) {')
            print(r'            _d3d11on12AppBufferUsage = pDesc->BufferUsage;')
            print(r'            _d3d11on12AppSampleDesc = pDesc->SampleDesc;')
            print(r'            d3dretrace::d3d11on12::fixupSwapChainDesc(&pDesc->SwapEffect, &pDesc->BufferCount, &pDesc->BufferDesc.Format, &pDesc->BufferUsage, &pDesc->SampleDesc, &pDesc->Flags);')
            print(r'        }')
            print(r'    }')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            print(r'    if (_isD3D11On12 && SUCCEEDED(_result) && ppSwapChain && *ppSwapChain) {')
            print(r'        *ppSwapChain = d3dretrace::d3d11on12::wrapSwapChain(*ppSwapChain, _origDevice, _d3d11on12AppBufferUsage, _d3d11on12AppSampleDesc);')
            print(r'    }')
            return

        if isRealFactory and method.name == 'CreateSwapChainForHwnd':
            print(r'    IUnknown *_origDevice = pDevice;')
            print(r'    bool _isD3D11On12 = retrace::driver == retrace::DRIVER_D3D11ON12 && d3dretrace::d3d11on12::isDevice(pDevice);')
            print(r'    DXGI_SWAP_CHAIN_DESC1 _fixedDesc1;')
            print(r'    DXGI_USAGE _d3d11on12AppBufferUsage = 0;')
            print(r'    DXGI_SAMPLE_DESC _d3d11on12AppSampleDesc = {1, 0};')
            print(r'    if (_isD3D11On12) {')
            print(r'        pDevice = d3dretrace::d3d11on12::getCommandQueue(pDevice);')
            print(r'        if (pDesc) {')
            print(r'            _fixedDesc1 = *pDesc;')
            print(r'            _d3d11on12AppBufferUsage = _fixedDesc1.BufferUsage;')
            print(r'            _d3d11on12AppSampleDesc = _fixedDesc1.SampleDesc;')
            print(r'            d3dretrace::d3d11on12::fixupSwapChainDesc(&_fixedDesc1.SwapEffect, &_fixedDesc1.BufferCount, &_fixedDesc1.Format, &_fixedDesc1.BufferUsage, &_fixedDesc1.SampleDesc, &_fixedDesc1.Flags);')
            print(r'            pDesc = &_fixedDesc1;')
            print(r'        }')
            print(r'    }')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            print(r'    if (_isD3D11On12 && SUCCEEDED(_result) && ppSwapChain && *ppSwapChain) {')
            print(r'        *ppSwapChain = static_cast<IDXGISwapChain1 *>(d3dretrace::d3d11on12::wrapSwapChain(*ppSwapChain, _origDevice, _d3d11on12AppBufferUsage, _d3d11on12AppSampleDesc));')
            print(r'    }')
            return

        if interface.name.startswith('IDXGIAdapter') and method.name == 'EnumOutputs':
            print(r'    if (Output != 0) {')
            print(r'        retrace::warning(call) << "ignoring output " << Output << "\n";')
            print(r'        Output = 0;')
            print(r'    }')

        # GPU counters are vendor specific and likely to fail, so use a
        # timestamp query instead, which is guaranteed to succeed
        if method.name == 'CreateCounter':
            if interface.name.startswith('ID3D10'):
                print(r'    D3D10_QUERY_DESC _queryDesc;')
                print(r'    _queryDesc.Query = D3D10_QUERY_TIMESTAMP;')
                print(r'    _queryDesc.MiscFlags = 0;')
                print(r'    _result = _this->CreateQuery(&_queryDesc, reinterpret_cast<ID3D10Query **>(ppCounter));')
                return
            if interface.name.startswith('ID3D11'):
                print(r'    D3D11_QUERY_DESC _queryDesc;')
                print(r'    _queryDesc.Query = D3D11_QUERY_TIMESTAMP;')
                print(r'    _queryDesc.MiscFlags = 0;')
                print(r'    _result = _this->CreateQuery(&_queryDesc, reinterpret_cast<ID3D11Query **>(ppCounter));')
                return
            # TODO(Josh): We need to do something for d3d12 counters here but this gets a lil more complex

        # Force driver
        if interface.name.startswith('IDXGIFactory') and method.name.startswith('EnumAdapters'):
            print(r'    if (Adapter != 0) {')
            print(r'        retrace::warning(call) << "ignoring non-default adapter " << Adapter << "\n";')
            print(r'        Adapter = 0;')
            print(r'    }')
            print(r'    if (retrace::driver != retrace::DRIVER_DEFAULT) {')
            print(r'        _result = d3dretrace::createAdapter(_this, IID_IDXGIAdapter1, (void **)ppAdapter);')
            print(r'    } else {')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            print(r'    }')
            return

        if interface.name.startswith('IDXGIFactory') and method.name.startswith('EnumAdapterByLuid'):
            print(r'    retrace::warning(call) << "ignoring adapter LUID, returning adapter 0\n";')
            print(r'    (void)AdapterLuid;')
            print(r'    if (retrace::driver != retrace::DRIVER_DEFAULT) {')
            print(r'        _result = d3dretrace::createAdapter(_this, riid, ppvAdapter);')
            print(r'    } else {')
            print(r'        if (ppvAdapter)')
            print(r'            *ppvAdapter = nullptr;')
            print(r'        IDXGIAdapter1 *_temp_adapter;')
            print(r'        _result = _this->EnumAdapters1(0, &_temp_adapter);')
            print(r'        if (SUCCEEDED(_result)) {')
            print(r'            _result = _temp_adapter->QueryInterface(riid, ppvAdapter);')
            print(r'            _temp_adapter->Release();')
            print(r'        }')
            print(r'    }')
            return

        if interface.name.startswith('IDXGIFactory') and method.name.startswith('EnumAdapterByGpuPreference'):
            print(r'    if (Adapter != 0) {')
            print(r'        retrace::warning(call) << "ignoring non-default adapter " << Adapter << "\n";')
            print(r'        Adapter = 0;')
            print(r'    }')
            print(r'    if (retrace::driver != retrace::DRIVER_DEFAULT) {')
            print(r'        _result = d3dretrace::createAdapter(_this, riid, ppvAdapter);')
            print(r'    } else {')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            print(r'    }')
            return

        if interface.name.startswith('IDXGIFactory') and method.name == 'CreateSoftwareAdapter':
            print(r'    const char *szSoftware = nullptr;')
            print(r'    switch (retrace::driver) {')
            print(r'    case retrace::DRIVER_REFERENCE:')
            print(r'        szSoftware = "d3d11ref.dll";')
            print(r'        break;')
            print(r'    case retrace::DRIVER_MODULE:')
            print(r'        szSoftware = retrace::driverModule;')
            print(r'        break;')
            print(r'    case retrace::DRIVER_SOFTWARE:')
            print(r'    default:')
            print(r'        szSoftware = "d3d10warp.dll";')
            print(r'        break;')
            print(r'    }')
            print(r'    Module = LoadLibraryA(szSoftware);')
            print(r'    if (!Module) {')
            print(r'        retrace::warning(call) << "failed to load " << szSoftware << "\n";')
            print(r'    }')
            # falls through to the generic invocation below

        Retracer.doInvokeInterfaceMethod(self, interface, method)

        # Keep retrying ID3D11VideoContext::DecoderBeginFrame when returns E_PENDING
        if interface.name == 'ID3D11VideoContext' and method.name == 'DecoderBeginFrame':
            print(r'    while (_result == D3DERR_WASSTILLDRAWING || _result == E_PENDING) {')
            print(r'        Sleep(1);')
            Retracer.doInvokeInterfaceMethod(self, interface, method)
            print(r'    }')
        # TODO(Josh): D3D12 Video

    def lookupDescriptor(self, arg, _type, handler):
        if arg.type is _type:
            print(r'    %s = g_D3D12DescriptorSlabs.%s(%s);' % (arg.name, handler, arg.name))
        if typeArrayOrPointer(arg, _type):
            real_name = r'_real_%s' % arg.name
            array_length = 1
            if isinstance(arg.type, stdapi.Array):
                array_length = arg.type.length
            print(r'    %s* %s = (%s *) (%s > 1024 ? nullptr : alloca(sizeof(%s) * %s));' % (_type, real_name, _type, array_length, _type, array_length))
            print(r'    std::vector<%s> _vec_%s;' % (_type, real_name))
            print(r'    if (%s > 1024) {' % array_length)
            print(r'        _vec_%s.resize(%s);' % (real_name, array_length))
            print(r'        %s = _vec_%s.data();' % (real_name, real_name))
            print(r'    }')
            print(r'    if (%s != nullptr) {' % arg.name)
            print(r'        for (UINT _i = 0; _i < %s; _i++)' % array_length)
            print(r'            %s[_i] = g_D3D12DescriptorSlabs.%s(%s[_i]);' % (real_name, handler, arg.name))
            print(r'        %s = %s;' % (arg.name, real_name))
            print(r'    }')

    def invokeInterfaceMethod(self, interface, method):
        # keep track of the last used device for state dumping
        if interface.name in ('ID3D10Device', 'ID3D10Device1'):
            print(r'    d3d10Dumper.bindDevice(_this);')
        if interface.name.startswith('ID3D11DeviceContext'):
            print(r'    d3d11Dumper.bindDevice(_this);')
        # Keep track of the last command queue, so that reading back the
        # swapchain can be ordered against the work that drew it.
        if interface.name.startswith('ID3D12CommandQueue'):
            print(r'    d3dstate::bindCommandQueue(_this);')

        # Forget devices, swapchains, etc, once destroyed.  Inherited
        # methods are only generated for the interface that declares them, so
        # this is IUnknown::Release, and _this can be any object.
        if method.name == 'Release':
            print(r'    if (call.ret->toUInt() == 0) {')
            print(r'        dxgiDumper.unbindDevice(_this);')
            print(r'        d3d10Dumper.unbindDevice(_this);')
            print(r'        d3d11Dumper.unbindParent(_this);')
            # Devices don't keep deferred contexts alive, unlike immediate ones
            print(r'        if (_this == d3d11Dumper.pLastDevice &&')
            print(r'            d3d11Dumper.pLastDevice->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED) {')
            print(r'            d3d11Dumper.unbindDevice(_this);')
            print(r'        }')
            print(r'        d3dstate::unbindCommandQueue(_this);')
            print(r'    }')

        # intercept private interfaces
        if method.name == 'QueryInterface':
            print(r'    if (!d3dretrace::overrideQueryInterface(_this, riid, ppvObj, &_result)) {')
            Retracer.invokeInterfaceMethod(self, interface, method)
            print(r'    }')
            return

        # A D3D11On12 device parents to the underlying D3D12 device's private
        # DXGI objects, not the ones the trace enumerated.  Keep the traced
        # adapter/factory identities instead, so their reference counts stay
        # consistent with the trace.
        if method.name == 'GetParent':
            print(r'    if (retrace::driver != retrace::DRIVER_D3D11ON12 ||')
            print(r'        !d3dretrace::d3d11on12::overrideGetParent(_this, riid, ppParent, &_result)) {')
            Retracer.invokeInterfaceMethod(self, interface, method)
            print(r'    }')
            return

        # Same reason as IDXGIObject::GetParent for IDXGIDevice::GetAdapter
        if interface.name.startswith('IDXGIDevice') and method.name == 'GetAdapter':
            print(r'    if (retrace::driver != retrace::DRIVER_D3D11ON12 ||')
            print(r'        !d3dretrace::d3d11on12::overrideGetAdapter(_this, (void **)pAdapter, &_result)) {')
            Retracer.invokeInterfaceMethod(self, interface, method)
            print(r'    }')
            return

        # create windows as necessary
        if method.name == 'CreateSwapChain':
            print(r'    d3dretrace::createWindowForSwapChain(pDesc);')
        if method.name == 'CreateSwapChainForHwnd':
            print(r'    hWnd = d3dretrace::createWindow(pDesc->Width, pDesc->Height);')
            print(r'    // DXGI_SCALING_NONE is only supported on Win8 and beyond')
            print(r'    if (pDesc->Scaling == DXGI_SCALING_NONE && !IsWindows8OrGreater()) {')
            print(r'        pDesc->Scaling = DXGI_SCALING_STRETCH;')
            print(r'    }')
        if method.name == 'CreateSwapChainForComposition':
            print(r'    HWND hWnd = d3dretrace::createWindow(pDesc->Width, pDesc->Height);')
            print(r'    _result = _this->CreateSwapChainForHwnd(pDevice, hWnd, pDesc, NULL, pRestrictToOutput, ppSwapChain);')
            self.checkResult(interface, method)
            return
        if method.name == 'CreateSwapChainForCompositionSurfaceHandle':
            print(r'    ComPtr<IDXGIFactory2> pFactory;')
            print(r'    _result = _this->QueryInterface(IID_IDXGIFactory2, &pFactory);')
            print(r'    assert(SUCCEEDED(_result));')
            print(r'    HWND hWnd = d3dretrace::createWindow(pDesc->Width, pDesc->Height);')
            print(r'    pDesc->Flags &= ~DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO;')
            print(r'    _result = pFactory->CreateSwapChainForHwnd(pDevice, hWnd, pDesc, NULL, pRestrictToOutput, ppSwapChain);')
            self.checkResult(interface, method)
            return
        if method.name == 'ResizeBuffers':
            print(r'    SwapChainFlags &= ~DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO;')
        if method.name == 'CreateTargetForHwnd':
            print(r'    hwnd = d3dretrace::createWindow(1024, 768);')

        if method.name == 'SetFullscreenState':
            print(r'    if (retrace::forceWindowed) {')
            print(r'         DXGI_SWAP_CHAIN_DESC Desc;')
            print(r'         _this->GetDesc(&Desc);')
            print(r'         if (Desc.BufferDesc.Format != DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM) {')
            print(r'             Fullscreen = FALSE;')
            print(r'             pTarget = nullptr;')
            print(r'        }')
            print(r'    }')

        # notify frame has been completed
        if interface.name.startswith('IDXGISwapChain') and method.name.startswith('Present'):
            # Reset _DO_NOT_WAIT flags. Otherwise they may fail, and we have no
            # way to cope with it (other than retry).
            print(r'    Flags &= ~DXGI_PRESENT_DO_NOT_WAIT;')
            if interface.name.startswith('IDXGISwapChainDWM'):
                print(r'    ComPtr<IDXGISwapChain> pSwapChain;')
                print(r'    if (SUCCEEDED(_this->QueryInterface(IID_IDXGISwapChain, &pSwapChain))) {')
                print(r'        dxgiDumper.bindDevice(pSwapChain.Get());')
                # Note which back buffer is being presented, while it still is.
                print(r'        d3dstate::notifyPresent(pSwapChain.Get());')
                print(r'    } else {')
                print(r'        assert(0);')
                print(r'    }')
            else:
                print(r'    dxgiDumper.bindDevice(_this);')
                # Note which back buffer is being presented, while it still is.
                print(r'    d3dstate::notifyPresent(_this);')
            print(r'    if ((Flags & DXGI_PRESENT_TEST) == 0) {')
            print(r'        retrace::frameComplete(call, true);')
            print(r'    }')

        if 'pSharedResource' in method.argNames():
            print(r'    if (pSharedResource) {')
            print(r'        retrace::warning(call) << "shared surfaces unsupported\n";')
            print(r'        pSharedResource = NULL;')
            print(r'    }')

        if interface.name.startswith('ID3D10Device') and method.name.startswith('OpenSharedResource'):
            print(r'    retrace::warning(call) << "replacing shared resource with checker pattern\n";')
            print(r'    _result = d3dretrace::createSharedResource(_this, ReturnedInterface, ppResource);')
            self.checkResult(interface, method)
            return
        if interface.name.startswith('ID3D11Device') and method.name == 'OpenSharedResource':
            # Some applications (e.g., video playing in IE11) create shared resources within the same process.
            # TODO: Generalize to other OpenSharedResource variants
            print(r'    retrace::map<HANDLE>::const_iterator it = _shared_handle_map.find(hResource);')
            print(r'    if (it == _shared_handle_map.end()) {')
            print(r'        retrace::warning(call) << "replacing shared resource with checker pattern\n";')
            print(r'        _result = d3dretrace::createSharedResource(_this, ReturnedInterface, ppResource);')
            self.checkResult(interface, method)
            print(r'    } else {')
            print(r'        hResource = it->second;')
            Retracer.invokeInterfaceMethod(self, interface, method)
            print(r'    }')
            return
        if interface.name.startswith('ID3D11Device') and method.name.startswith('OpenSharedResource'):
            print(r'    retrace::warning(call) << "replacing shared resource with checker pattern\n";')
            print(r'    _result = d3dretrace::createSharedResource(_this, ReturnedInterface, ppResource);')
            if method.name == 'OpenSharedResourceByName':
                print(r'    (void)lpName;')
                print(r'    (void)dwDesiredAccess;')
            else:
                print(r'    (void)hResource;')
            self.checkResult(interface, method)
            return

        if method.name == 'Map' and not interface.name.startswith('ID3D12Resource'):
            # Reset _DO_NOT_WAIT flags. Otherwise they may fail, and we have no
            # way to cope with it (other than retry).
            mapFlagsArg = method.getArgByName('MapFlags')
            for flag in mapFlagsArg.type.values:
                if flag.endswith('_MAP_FLAG_DO_NOT_WAIT'):
                    print(r'    MapFlags &= ~%s;' % flag)

        if method.name.startswith('UpdateSubresource'):
            # The D3D10 debug layer is buggy (or at least inconsistent with the
            # runtime), as it seems to estimate and enforce the data size based on the
            # SrcDepthPitch, even for non 3D textures, but in some traces
            # SrcDepthPitch is garbage for non 3D textures.
            # XXX: It also seems to expect padding bytes at the end of the last
            # row, but we never record (or allocate) those...
            print(r'    if (retrace::debug >= 2 && pDstBox && pDstBox->front == 0 && pDstBox->back == 1) {')
            print(r'        SrcDepthPitch = 0;')
            print(r'    }')

        if method.name == 'SetGammaControl':
            # This method is only supported while in full-screen mode
            print(r'    if (retrace::forceWindowed) {')
            print(r'        return;')
            print(r'    }')

        if method.name == 'GetData':
            print(r'    pData = DataSize ? _allocator.alloc(DataSize) : nullptr;')
            print(r'    do {')
            self.doInvokeInterfaceMethod(interface, method)
            print(r'        GetDataFlags = 0; // Prevent infinite loop')
            print(r'    } while (_result == S_FALSE);')
            self.checkResult(interface, method)
            print(r'    return;')

        # We don't capture multiple processes, so don't wait keyed mutexes to
        # avoid deadlocks.  However it's important to try honouring the
        # IDXGIKeyedMutex interfaces so that single processes using multiple
        # contexts work reliably, by ensuring pending commands get flushed.
        if method.name == 'AcquireSync':
            print(r'    dwMilliseconds = 0;')

        for arg in method.args:
            self.lookupDescriptor(arg, d3d12.D3D12_CPU_DESCRIPTOR_HANDLE, 'LookupCPUDescriptorHandle')
            self.lookupDescriptor(arg, d3d12.D3D12_GPU_DESCRIPTOR_HANDLE, 'LookupGPUDescriptorHandle')

            if arg.type is d3d12.D3D12_GPU_VIRTUAL_ADDRESS:
                print(r'    %s = g_D3D12AddressSlabs.LookupSlab(%s);' % (arg.name, arg.name))

        if interface.name.startswith('ID3D12'):
            if method.name in ('CreateCommandQueue', 'CreateCommandQueue1'):
                # Disable GPU timeout
                print('    D3D12_COMMAND_QUEUE_DESC _desc = *pDesc;')
                print('    _desc.Flags |= D3D12_COMMAND_QUEUE_FLAG_DISABLE_GPU_TIMEOUT;')
                print('    pDesc = &_desc;')

            if method.name == 'CreateShaderCacheSession':
                # Don't touch the application's cache on disk
                print('    D3D12_SHADER_CACHE_SESSION_DESC _desc = *pDesc;')
                print('    _desc.Mode = D3D12_SHADER_CACHE_MODE_MEMORY;')
                print('    _desc.Flags = D3D12_SHADER_CACHE_FLAG_NONE;')
                print('    pDesc = &_desc;')

            if method.name == 'SetEventOnCompletion':
                print('     if (hEvent)')
                print('     {')
                print('         std::unique_lock<std::mutex> lock(g_D3D12FenceEventMapMutex);')
                print('         auto _fence_event_iter = g_D3D12FenceEventMap.find(hEvent);')
                print('         if (_fence_event_iter == g_D3D12FenceEventMap.end()) {')
                print('             HANDLE event = CreateEventEx(NULL, FALSE, FALSE, EVENT_ALL_ACCESS);')
                print('             g_D3D12FenceEventMap.insert(std::make_pair(hEvent, event));')
                print('             hEvent = event;')
                print('         } else {')
                print('             hEvent = _fence_event_iter->second;')
                print('         }')
                print('     }')

            if method.name == 'IASetVertexBuffers':
                # TODO(Josh): MAKE THIS AUTOGEN
                print('    D3D12_VERTEX_BUFFER_VIEW _real_views[D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];')
                print('    for (UINT i = 0; i < NumViews; i++) {')
                print('        _real_views[i] = pViews[i];')
                print('        _real_views[i].BufferLocation = g_D3D12AddressSlabs.LookupSlab(_real_views[i].BufferLocation);')
                print('    }')
                print('    pViews = _real_views;')

            if method.name == 'IASetIndexBuffer':
                # TODO(Josh): MAKE THIS AUTOGEN
                print('    D3D12_INDEX_BUFFER_VIEW _real_view;')
                print('    if (pView) {')
                print('        _real_view = *pView;')
                print('        _real_view.BufferLocation = g_D3D12AddressSlabs.LookupSlab(_real_view.BufferLocation);')
                print('        pView = &_real_view;')
                print('    }')

            if method.name == 'CreateConstantBufferView':
                # TODO(Josh): MAKE THIS AUTOGEN
                print('    D3D12_CONSTANT_BUFFER_VIEW_DESC _real_desc;')
                print('    if (pDesc) {')
                print('        _real_desc = *pDesc;')
                print('        _real_desc.BufferLocation = g_D3D12AddressSlabs.LookupSlab(_real_desc.BufferLocation);')
                print('        pDesc = &_real_desc;')
                print('    }')

            if method.name == 'WriteBufferImmediate':
                # TODO(Josh): MAKE THIS AUTOGEN
                print('    for (UINT i = 0; i < Count; i++)')
                print('         pParams[i].Dest = g_D3D12AddressSlabs.LookupSlab(pParams[i].Dest);')

        if method.name == 'CreatePipelineLibrary':
            # Make a fake pipeline library, so we can still make the state objects.
            print('    *ppPipelineLibrary = reinterpret_cast<void*>(new _D3D12FakePipelineLibrary(_this));')
            print('    _result = S_OK;')
        else:
            Retracer.invokeInterfaceMethod(self, interface, method)

        if method.name == 'GetCPUDescriptorHandleForHeapStart':
            print('    UINT64 _fake_descriptor_ptr = call.ret->toStruct()->members[0]->toUInt();')
            print('    g_D3D12DescriptorSlabs.RegisterSlabPartialCPU(_fake_descriptor_ptr, _result);')

        if method.name == 'GetGPUDescriptorHandleForHeapStart':
            print('    UINT64 _fake_descriptor_ptr = call.ret->toStruct()->members[0]->toUInt();')
            print('    g_D3D12DescriptorSlabs.RegisterSlabPartialGPU(_fake_descriptor_ptr, _result);')

        if method.name in ('GetCPUDescriptorHandleForHeapStart', 'GetGPUDescriptorHandleForHeapStart'):
            print('    D3D12_DESCRIPTOR_HEAP_DESC _desc = _this->GetDesc();')
            print('    ComPtr<ID3D12Device> _device;')
            print('    _this->GetDevice(IID_ID3D12Device, (void **)&_device);')
            print('    g_D3D12DescriptorSlabs.RegisterSlabPartialIncrement(_fake_descriptor_ptr, _device->GetDescriptorHandleIncrementSize(_desc.Type));')

        if method.name == 'GetGPUVirtualAddress':
            print('    D3D12_GPU_VIRTUAL_ADDRESS _fake_va = call.ret->toUInt();')
            print('    g_D3D12AddressSlabs.RegisterSlab(_fake_va, _result);')

        if method.name == 'GetCompletedValue':
            print('    UINT64 _traced_result = call.ret->toUInt();')
            print('    if (_result < _traced_result)')
            print('    {')
            print('        HANDLE _wait_event = CreateEventEx(NULL, FALSE, FALSE, EVENT_ALL_ACCESS);')
            print('        _this->SetEventOnCompletion(_traced_result, _wait_event);')
            print('        WaitForSingleObject(_wait_event, INFINITE);')
            print('    }')

        # process events after presents
        if interface.name.startswith('IDXGISwapChain') and method.name.startswith('Present'):
            print(r'    d3dretrace::processEvents();')

        if method.name in ('Map', 'Unmap'):
            if interface.name.startswith('ID3D12'):
                print('    _D3D12_MAP_REPLAY_DESC & _desc = g_MapsD3D12[_this][Subresource];')
                print('    void * & _pbData = _desc.pData;')
            elif interface.name.startswith('ID3D11DeviceContext'):
                print('    void * & _pbData = g_Maps[_this][SubresourceKey(pResource, Subresource)];')
            else:
                subresourceArg = method.getArgByName('Subresource')
                if subresourceArg is None:
                    print('    UINT Subresource = 0;')
                print('    void * & _pbData = g_Maps[0][SubresourceKey(_this, Subresource)];')

        if method.name == 'Map':
            if interface.name.startswith('ID3D12'):
                print('    size_t _MappedSize = size_t(_getMapSize(_this, Subresource));')
                print('    if (ppData && !_pbData)')
                print('        _pbData = *ppData;')
                print('    _desc.RefCount++;')
                print('    if (!_pbData)')
                print('        return;')
            else:
                print('    _MAP_DESC _MapDesc;')
                print('    _getMapDesc(_this, %s, _MapDesc);' % ', '.join(method.argNames()))
                print('    size_t _MappedSize = _MapDesc.Size;')
                print('    if (_MapDesc.Size) {')
                print('        _pbData = _MapDesc.pData;')
                if interface.name.startswith('ID3D11DeviceContext'):
                    # Prevent false warnings on 1D and 2D resources, since the
                    # pitches are often junk there...
                    print('        _normalizeMap(pResource, pMappedResource);')
                else:
                    print('        _pbData = _MapDesc.pData;')
                print('    } else {')
                print('        return;')
                print('    }')

        if method.name == 'Unmap':
            if interface.name.startswith('ID3D12'):
                print('    if (_desc.RefCount && --_desc.RefCount == 0) {')
                print('        if (_pbData)')
                print('            retrace::delRegionByPointerAndSize(_pbData, size_t(_getMapSize(_this, Subresource)));')
            else:
                print('    if (_pbData) {')
                print('        retrace::delRegionByPointer(_pbData);')
            print('        _pbData = 0;')
            print('    }')

        if interface.name.startswith('ID3D11VideoContext'):
            if method.name == 'GetDecoderBuffer':
                print('    if (*ppBuffer && *pBufferSize) {')
                print('        g_Maps[nullptr][SubresourceKey(_this, Type)] = *ppBuffer;')
                print('    }')
            if method.name == 'ReleaseDecoderBuffer':
                print('    SubresourceKey _mappingKey(_this, Type);')
                print('    void *_pBuffer = g_Maps[nullptr][_mappingKey];')
                print('    if (_pBuffer) {')
                print('        retrace::delRegionByPointer(_pBuffer);')
                print('        g_Maps[nullptr][_mappingKey] = 0;')
                print('    }')

        # Attach shader byte code for lookup
        if 'pShaderBytecode' in method.argNames():
            ppShader = method.args[-1]
            assert ppShader.output
            print(r'    if (retrace::dumpingState && SUCCEEDED(_result)) {')
            print(r'        (*%s)->SetPrivateData(d3dstate::GUID_D3DSTATE, BytecodeLength, pShaderBytecode);' % ppShader.name)
            print(r'    }')

        if method.name == 'CreateBuffer':
            ppBuffer = method.args[-1]
            print(r'    if (retrace::dumpingState && SUCCEEDED(_result)) {')
            print(r'       char label[32];')
            print(r'       snprintf(label, sizeof label, "0x%%llx", call.arg(%u).toArray()->values[0]->toUIntPtr());' % ppBuffer.index)
            print(r'        (*%s)->SetPrivateData(WKPDID_D3DDebugObjectName, strlen(label)+1, label);' % ppBuffer.name)
            print(r'    }')

    def retraceInterfaceMethodBody(self, interface, method):
        Retracer.retraceInterfaceMethodBody(self, interface, method)

        # Add pitch swizzling information to the region
        # TODO(Josh): Any way we can fudge this to make pitches device agnostic on D3D12?
        if method.name == 'Map' and interface.name not in ('ID3D10Buffer', 'ID3D10Texture1D', 'ID3D12Resource'):
            if interface.name.startswith('ID3D11DeviceContext'):
                outArg = method.getArgByName('pMappedResource')
                memberNames = ('pData', 'RowPitch', 'DepthPitch')
            elif interface.name.startswith('ID3D10'):
                outArg = method.args[-1]
                memberNames = ('pData', 'RowPitch', 'DepthPitch')
            elif interface.name == 'IDXGISurface':
                outArg = method.getArgByName('pLockedRect')
                memberNames = ('pBits', 'Pitch', None)
            else:
                raise NotImplementedError
            struct = outArg.type.type
            dataMemberName, rowPitchMemberName, depthPitchMemberName = memberNames
            dataMemberIndex = struct.getMemberByName(dataMemberName)
            rowPitchMemberIndex = struct.getMemberByName(rowPitchMemberName)
            print(r'    if (_pbData && %s->%s != 0) {' % (outArg.name, rowPitchMemberName))
            print(r'        const trace::Array *_%s = call.arg(%u).toArray();' % (outArg.name, outArg.index))
            print(r'        if (%s) {' % outArg.name)
            print(r'            const trace::Struct *_struct = _%s->values[0]->toStruct();' % (outArg.name))
            print(r'            if (_struct) {')
            print(r'                unsigned long long traceAddress = _struct->members[%u]->toUIntPtr();' % dataMemberIndex)
            print(r'                int traceRowPitch = _struct->members[%u]->toSInt();' % rowPitchMemberIndex)
            print(r'                int realRowPitch = %s->%s;' % (outArg.name, rowPitchMemberName))
            print(r'                if (realRowPitch && traceRowPitch != realRowPitch) {')
            print(r'                    retrace::setRegionPitch(traceAddress, 2, traceRowPitch, realRowPitch);')
            print(r'                }')
            try:
                depthPitchMemberIndex = struct.getMemberByName(depthPitchMemberName)
            except ValueError:
                assert len(struct.members) < 3
                pass
            else:
                assert depthPitchMemberName == 'DepthPitch'
                print(r'                if (%s->DepthPitch) {' % outArg.name)
                print(r'                    retrace::checkMismatch(call, "DepthPitch", _struct->members[%u], %s->DepthPitch);' % (struct.getMemberByName('DepthPitch'), outArg.name))
                print(r'                }')
            print(r'            }')
            print(r'        }')
            print(r'    }')

    def checkResult(self, interface, methodOrFunction):
        if interface is not None and interface.name == 'IDXGIKeyedMutex' and methodOrFunction.name == 'AcquireSync':
            print(r'    if (_result != S_OK) {')
            print(r'        retrace::failed(call, _result);')
            self.handleFailure(interface, methodOrFunction)
            print(r'    }')
            return

        Retracer.checkResult(self, interface, methodOrFunction)

        # D3D12 state can only be dumped through a swapchain, so bind it now
        # rather than on the first Present.  D3D10 and D3D11 bind their devices.
        if interface is not None and \
           interface.name.startswith('IDXGIFactory') and \
           interface.name != 'IDXGIFactoryDWM' and \
           methodOrFunction.name.startswith('CreateSwapChain'):
            print(r'    {')
            print(r'        ComPtr<ID3D12CommandQueue> _pCommandQueue;')
            print(r'        if (SUCCEEDED(pDevice->QueryInterface(IID_ID3D12CommandQueue, (void **)&_pCommandQueue))) {')
            print(r'            d3dstate::bindCommandQueue(_pCommandQueue.Get());')
            print(r'            dxgiDumper.bindDevice(*ppSwapChain);')
            print(r'        }')
            print(r'    }')

    def extractArg(self, function, arg, arg_type, lvalue, rvalue):
        # Set object names
        if function.name == 'SetPrivateData' and arg.name == 'pData':
            iid = function.args[0].name
            print(r'    if (%s != WKPDID_D3DDebugObjectName) {' % iid)
            print(r'        return;')
            print(r'    }')
            # Interpret argument as string
            Retracer.extractArg(self, function, arg, LPCSTR, lvalue, rvalue)
            print(r'    if (!pData) {')
            print(r'        return;')
            print(r'    }')
            print(r'    assert(DataSize >= strlen((const char *)pData));')
            print(r'    // Some applications include the trailing zero terminator in the data')
            print(r'    DataSize = strlen((const char *)pData);')
            return

        Retracer.extractArg(self, function, arg, arg_type, lvalue, rvalue)


def main():
    print(r'#define INITGUID')
    print()
    print(r'#include <string.h>')
    print()
    print(r'#include <iostream>')
    print(r'#include <mutex>')
    print()
    print(r'#include "d3dretrace.hpp"')
    print(r'#include "os_version.hpp"')
    print()
    print(r'#include "d3dretrace_dxgi.hpp"')
    print(r'#include "d3d10imports.hpp"')
    print(r'#include "d3d10size.hpp"')
    print(r'#include "d3d10state.hpp"')
    print(r'#include "d3d11imports.hpp"')
    print(r'#include "d3d11size.hpp"')
    print(r'#include "d3d12imports.hpp"')
    print(r'#include "d3d12size.hpp"')
    print(r'#include "d3d12slab.hpp"')
    print(r'#include "d3d12va.hpp"')
    print(r'#include "d3d12pipelinelibrary.hpp"')
    print(r'#include "dcompimports.hpp"')
    print(r'#include "d3dstate.hpp"')
    print(r'#include "d3d9imports.hpp" // D3DERR_WASSTILLDRAWING')
    print()
    print('''static d3dretrace::D3DDumper<IDXGISwapChain> dxgiDumper;''')
    print('''static d3dretrace::D3DDumper<ID3D10Device> d3d10Dumper;''')
    print('''static d3dretrace::D3DChildDumper<ID3D11DeviceContext, ID3D11Device> d3d11Dumper;''')
    print()
    print('_D3D12_DESCRIPTOR_RESOLVER g_D3D12DescriptorSlabs;')
    print('_D3D12_ADDRESS_SLAB_RESOLVER<D3D12_GPU_VIRTUAL_ADDRESS> g_D3D12AddressSlabs;')
    print('std::map<HANDLE, HANDLE> g_D3D12FenceEventMap;')
    print('std::mutex g_D3D12FenceEventMapMutex;')
    print()

    api = API()
    api.addModule(dxgi)
    api.addModule(d3d10)
    api.addModule(d3d10_1)
    api.addModule(d3d11)
    api.addModule(d3d12.d3d12)
    api.addModule(dcomp)

    retracer = D3DRetracer()
    retracer.retraceApi(api)


if __name__ == '__main__':
    main()
