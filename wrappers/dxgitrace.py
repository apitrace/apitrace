##########################################################################
#
# Copyright 2008-2009 VMware, Inc.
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


import sys
from typing import cast
from dlltrace import DllTracer
from trace import getWrapperInterfaceName
from specs import stdapi
from specs.stdapi import API
from specs.winapi import REFIID
from specs import dxgi
from specs import d3d10
from specs import d3d11
from specs import d3d12
from specs import dcomp
from specs import d3d9

def typeArrayOrPointer(arg, type_):
    return (isinstance(arg.type, stdapi.Pointer) and arg.type.type is type_) or \
           (isinstance(arg.type, stdapi.Pointer) and isinstance(arg.type.type, stdapi.Const) and arg.type.type.type is type_) or \
           (isinstance(arg.type, stdapi.Array) and arg.type.type is type_) or \
           (isinstance(arg.type, stdapi.Array) and isinstance(arg.type.type, stdapi.Const) and arg.type.type.type is type_)

createCommittedResourceMethods = (
    'CreateCommittedResource',
    'CreateCommittedResource1',
    'CreateCommittedResource2',
    'CreateCommittedResource3',
)

openExistingHeapFromAddressMethods = (
    'OpenExistingHeapFromAddress',
    'OpenExistingHeapFromAddress1',
)

createPlacedResourceMethods = (
    'CreatePlacedResource',
    'CreatePlacedResource1',
    'CreatePlacedResource2',
)

class D3DCommonTracer(DllTracer):

    def serializeArgValue(self, function, arg):
        # Dump shaders as strings
        if isinstance(arg.type, stdapi.Blob) and arg.name.startswith('pShaderBytecode'):
            print('    DumpShader(trace::localWriter, %s, %s);' % (arg.name, arg.type.size))
            return

        # Serialize the swap-chain dimensions
        if function.name.startswith('CreateSwapChain') and arg.name == 'pDesc' \
           or arg.name == 'pSwapChainDesc':
            assert isinstance(arg.type, stdapi.Pointer)
            descType = arg.type.type.mutable()
            print(r'    %s *_pSwapChainDesc = nullptr;' % descType)
            print(r'    %s _SwapChainDesc;' % descType)
            print(r'    if (%s) {' % arg.name)
            print(r'        _SwapChainDesc = *%s;' % arg.name)
            if self.interface is not None and self.interface.name.endswith('DWM'):
                # Obtain size from the output
                print(r'        assert(pOutput);')
                print(r'        DXGI_OUTPUT_DESC _OutputDesc;')
                print(r'        if (SUCCEEDED(pOutput->GetDesc(&_OutputDesc))) {')
                print(r'            _SwapChainDesc.BufferDesc.Width  = _OutputDesc.DesktopCoordinates.right  - _OutputDesc.DesktopCoordinates.left;')
                print(r'            _SwapChainDesc.BufferDesc.Height = _OutputDesc.DesktopCoordinates.bottom - _OutputDesc.DesktopCoordinates.top;')
                print(r'        }')
            elif function.name == 'CreateSwapChainForHwnd':
                # Obtain size from the window
                print(r'        RECT _rect;')
                print(r'        if (GetClientRect(hWnd, &_rect)) {')
                print(r'            if (%s->Width == 0) {' % arg.name)
                print(r'                _SwapChainDesc.Width = _rect.right  - _rect.left;')
                print(r'            }')
                print(r'            if (%s->Height == 0) {' % arg.name)
                print(r'                _SwapChainDesc.Height = _rect.bottom - _rect.top;')
                print(r'            }')
                print(r'        }')
            elif function.name.startswith('CreateSwapChainFor'):
                # TODO
                pass
            else:
                # Obtain size from the window
                print(r'        RECT _rect;')
                print(r'        if (GetClientRect(%s->OutputWindow, &_rect)) {' % arg.name)
                print(r'            if (%s->BufferDesc.Width == 0) {' % arg.name)
                print(r'                _SwapChainDesc.BufferDesc.Width = _rect.right  - _rect.left;')
                print(r'            }')
                print(r'            if (%s->BufferDesc.Height == 0) {' % arg.name)
                print(r'                _SwapChainDesc.BufferDesc.Height = _rect.bottom - _rect.top;')
                print(r'            }')
                print(r'        }')
            print(r'        _pSwapChainDesc = &_SwapChainDesc;')
            print(r'    }')
            self.serializeValue(arg.type, '_pSwapChainDesc')
            return

        # Serialize object names
        if function.name == 'SetPrivateData' and arg.name == 'pData':
            iid = function.args[0].name
            print(r'    if (%s == WKPDID_D3DDebugObjectName) {' % iid)
            print(r'        trace::localWriter.writeString(static_cast<const char *>(pData), DataSize);')
            print(r'    } else {')
            DllTracer.serializeArgValue(self, function, arg)
            print(r'    }')
            return

        DllTracer.serializeArgValue(self, function, arg)

    # Interfaces that need book-keeping for maps
    mapInterfaces = (
        dxgi.IDXGISurface,
        d3d10.ID3D10Resource,
    )
    
    def enumWrapperInterfaceVariables(self, interface):
        variables = DllTracer.enumWrapperInterfaceVariables(self, interface)
        
        # Add additional members to track maps
        if interface.hasBase(*self.mapInterfaces):
            variables += [
                ('_MAP_DESC', 'm_MapDesc', None),
                ('MemoryShadow', 'm_MapShadow', None),
            ]
        if interface.hasBase(d3d11.ID3D11DeviceContext):
            variables += [
                ('std::map< std::pair<ID3D11Resource *, UINT>, _MAP_DESC >', 'm_MapDescs', None),
                ('std::map< std::pair<ID3D11Resource *, UINT>, MemoryShadow >', 'm_MapShadows', None),
            ]
        if interface.hasBase(d3d11.ID3D11VideoContext):
            variables += [
                ('std::map<UINT, std::pair<void *, UINT> >', 'm_MapDesc', None),
            ]
        if interface.hasBase(d3d12.ID3D12DescriptorHeap):
            variables += [
                ('UINT64', 'm_DescriptorSlab', None),
            ]
        if interface.hasBase(d3d12.ID3D12Resource):
            variables += [
                ('D3D12_GPU_VIRTUAL_ADDRESS', 'm_FakeAddress', '0'),
                ('std::mutex', 'm_RefCountMutex', None)
            ]
        if interface.hasBase(d3d12.ID3D12Heap):
            variables += [
                ('std::mutex', 'm_RefCountMutex', None)
            ]

        return variables

    def implementWrapperInterfaceMethodBody(self, interface, base, method):
        result_name = '_result'

        if interface.name.startswith('ID3D12'):
            # Ensure ordering for functions that interact with fences
            # Otherwise we can have races if we have eg.
            # GetCompletedValue and then Signal
            has_fence = False
            if method.sideeffects:
                if interface in (d3d12.ID3D12Fence, d3d12.ID3D12Fence1):
                    has_fence = True
                for arg in method.args:
                    if isinstance(arg.type, stdapi.ObjPointer) and arg.type.type in (d3d12.ID3D12Fence, d3d12.ID3D12Fence1):
                        has_fence = True
            if has_fence:
                print('    std::unique_lock<std::mutex> _ordering_lock{ g_D3D12FenceOrderingMutex };')

            if method.name == 'GetCPUDescriptorHandleForHeapStart':
                # ptr is only SIZE_T wide, hence the cast on 32-bit.
                print('    D3D12_CPU_DESCRIPTOR_HANDLE _fake_result = D3D12_CPU_DESCRIPTOR_HANDLE { static_cast<SIZE_T>(m_DescriptorSlab) };')

            if method.name == 'GetGPUDescriptorHandleForHeapStart':
                print('    D3D12_GPU_DESCRIPTOR_HANDLE _fake_result = D3D12_GPU_DESCRIPTOR_HANDLE { m_DescriptorSlab };')

            if method.name == 'GetGPUVirtualAddress':
                print('    D3D12_GPU_VIRTUAL_ADDRESS _fake_result = m_FakeAddress;')
                print('    assert(_fake_result != 0);')

            if method.name == 'GetDescriptorHandleIncrementSize':
                print('    UINT _fake_result = _DescriptorIncrementSize;')

            if method.name == 'Unmap':
                result_name = ''

            if method.name in ('GetCPUDescriptorHandleForHeapStart', 'GetGPUDescriptorHandleForHeapStart', 'GetGPUVirtualAddress', 'GetDescriptorHandleIncrementSize'):
                result_name = '_fake_result'

            if method.name in ('Map', 'ExecuteCommandLists') + openExistingHeapFromAddressMethods + createCommittedResourceMethods + createPlacedResourceMethods:
                print('    std::unique_lock<std::recursive_mutex> _ordering_lock{ g_D3D12AddressMappingsMutex };')

            if method.name == 'ExecuteCommandLists':
                print('    _flush_mappings();')

            if method.name in openExistingHeapFromAddressMethods:
                # Before the call, so that the memory exists when replaying it
                print('    _D3D12_MAP_DESC _heap_mapping = _shadow_heap_memory(pAddress);')

            # Disable raytracing (we don't support that right now.)
            # Needs GPU VAs in buffers and such.
            if method.name in ('CreateStateObject', 'AddToStateObject'):
                print('    return E_NOTIMPL;')

            # Need to unmap the resource if the last public reference is
            # eliminated.
            if interface.hasBase(d3d12.ID3D12Resource, d3d12.ID3D12Heap):
                if method.name == 'AddRef':
                    # Need to lock here to avoid another thread potentially
                    # releasing while we are flushing.
                    print('    std::unique_lock<std::mutex> _lock{ m_RefCountMutex };')
                if method.name == 'QueryInterface':
                    # Need to lock here to avoid another thread potentially
                    # releasing while we are flushing.
                    print('    std::unique_lock<std::mutex> _lock{ m_RefCountMutex };')
                if method.name == 'Release':
                    # Need to lock here to avoid another thread potentially
                    # releasing while we are flushing.
                    print('    std::unique_lock<std::mutex> _lock{ m_RefCountMutex };')
                    # TODO(Josh): Make this less... hacky to get the reference.
                    print('    m_pInstance->AddRef();')
                    print('    ULONG _current_ref = m_pInstance->Release();')
                    # If the current ref is 1, then the next one with be 0,
                    # therefore we need to unmap the resource here to
                    # avoid a dangling ptr.
                    print('    std::unique_lock<std::recursive_mutex> _ordering_lock;')
                    print('    if (_current_ref == 1) {')
                    print('        _ordering_lock = std::unique_lock<std::recursive_mutex>{ g_D3D12AddressMappingsMutex };')
                    print('        _unmap_all(m_pInstance);')
                    print('    }')

        if method.getArgByName('pInitialData'):
            pDesc1 = method.getArgByName('pDesc1')
            if pDesc1 is not None:
                print(r'    %s pDesc = pDesc1;' % (pDesc1.type,))

        if method.name in ('Map', 'Unmap') and not interface.name.startswith('ID3D12'):
            # On D3D11 Map/Unmap is not a resource method, but a context method instead.
            resourceArg = method.getArgByName('pResource')
            if resourceArg is None:
                print('    _MAP_DESC & _MapDesc = m_MapDesc;')
                print('    MemoryShadow & _MapShadow = m_MapShadow;')
                print('    %s *pResourceInstance = m_pInstance;' % interface.name)
            else:
                print(r'    static bool _warned = false;')
                print(r'    if (_this->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED && !_warned) {')
                print(r'        os::log("apitrace: warning: map with deferred context may not be reliably traced\n");')
                print(r'        _warned = true;')
                print(r'    }')
                print('    _MAP_DESC & _MapDesc = m_MapDescs[std::pair<%s, UINT>(pResource, Subresource)];' % resourceArg.type)
                print('    MemoryShadow & _MapShadow = m_MapShadows[std::pair<%s, UINT>(pResource, Subresource)];' % resourceArg.type)
                print('    Wrap%spResourceInstance = static_cast<Wrap%s>(%s);' % (resourceArg.type, resourceArg.type, resourceArg.name))

        if method.name == 'Unmap' and not interface.name.startswith('ID3D12'):
            print('    if (_MapDesc.Size && _MapDesc.pData) {')
            print('        if (_shouldShadowMap(pResourceInstance)) {')
            print('            _MapShadow.update(trace::fakeMemcpy);')
            print('        } else {')
            self.emit_memcpy('_MapDesc.pData', '_MapDesc.Size')
            print('        }')
            print('    }')

        if interface.hasBase(d3d11.ID3D11VideoContext) and \
           method.name == 'ReleaseDecoderBuffer':
            print('    std::map<UINT, std::pair<void *, UINT> >::iterator it = m_MapDesc.find(Type);')
            print('    if (it != m_MapDesc.end()) {')
            self.emit_memcpy('it->second.first', 'it->second.second')
            print('        m_MapDesc.erase(it);')
            print('    }')

        DllTracer.implementWrapperInterfaceMethodBody(self, interface, base, method,
                                                      None if result_name == '_result' else result_name)

        if method.name in ('GetCPUDescriptorHandleForHeapStart', 'GetGPUDescriptorHandleForHeapStart', 'GetGPUVirtualAddress', 'GetDescriptorHandleIncrementSize'):
            print('    return _fake_result;')

        if method.name == 'Map':
            if interface.name.startswith('ID3D12'):
                print('    if (SUCCEEDED(_result))')
                print('        _map_subresource(m_pInstance, Subresource, ppData ? *ppData : nullptr);')
            else:
                # NOTE: recursive locks are explicitly forbidden
                print('    if (SUCCEEDED(_result)) {')
                print('        _getMapDesc(_this, %s, _MapDesc);' % ', '.join(method.argNames()))
                print('        if (_MapDesc.pData && _shouldShadowMap(pResourceInstance)) {')
                if interface.name.startswith('IDXGI') or \
                method.getArgByName('MapType') is None:
                    print('            (void)_MapShadow;')
                else:
                    print('            bool _discard = MapType == 4 /* D3D1[01]_MAP_WRITE_DISCARD */;')
                    print('            _MapShadow.cover(_MapDesc.pData, _MapDesc.Size, _discard);')
                print('        }')
                print('    } else {')
                print('        _MapDesc.pData = NULL;')
                print('        _MapDesc.Size = 0;')
                print('    }')

        if method.name in openExistingHeapFromAddressMethods:
            print('    if (SUCCEEDED(_result) && ppvHeap) {')
            print('        auto *pHeap = *reinterpret_cast<WrapID3D12Heap**>(ppvHeap);')
            print('        _map_heap(pHeap->m_pInstance, std::move(_heap_mapping));')
            print('    }')

        if interface.hasBase(d3d11.ID3D11VideoContext) and \
           method.name == 'GetDecoderBuffer':
            print('    if (SUCCEEDED(_result)) {')
            print('        m_MapDesc[Type] = std::make_pair(*ppBuffer, *pBufferSize);')
            print('    } else {')
            print('        m_MapDesc[Type] = std::make_pair(nullptr, 0);')
            print('    }')

        if interface.name.startswith('ID3D12'):
            if method.name == 'CreateDescriptorHeap':
                print('    if (SUCCEEDED(_result)) {')
                print('        WrapID3D12DescriptorHeap* _descriptor_heap_wrap = (*reinterpret_cast<WrapID3D12DescriptorHeap**>(ppvHeap));')
                print('        _descriptor_heap_wrap->m_DescriptorSlab = g_D3D12DescriptorSlabs.RegisterSlab(_descriptor_heap_wrap->m_pInstance->GetCPUDescriptorHandleForHeapStart(), _descriptor_heap_wrap->m_pInstance->GetGPUDescriptorHandleForHeapStart(), m_pInstance->GetDescriptorHandleIncrementSize(pDescriptorHeapDesc->Type));')
                print('    }')

            if method.name in createCommittedResourceMethods + createPlacedResourceMethods:
                descArg = method.getArgByName('pResourceDesc') or method.getArgByName('pDesc')
                # Create a fake GPU VA for buffers.
                # There's no resource when the application is only validating
                # the arguments.
                print('    if (SUCCEEDED(_result) && ppvResource && *ppvResource) {')
                print('        WrapID3D12Resource* _resource_wrap = *reinterpret_cast<WrapID3D12Resource**>(ppvResource);')
                print('        if (%s->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER) {' % descArg.name)
                print('            _resource_wrap->m_FakeAddress = g_D3D12AddressSlabs.RegisterSlab(_resource_wrap->m_pInstance->GetGPUVirtualAddress());')
                print('        }')
                # Map ahead of time to avoid suballocation/zero-ing and stuff breaking our write watch
                print('        if (_get_heap_flags(_resource_wrap->m_pInstance) & D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH) {') 
                print('            UINT _subresource_count = _getSubresourceCount(_resource_wrap->m_pInstance);')
                print('            for (UINT i = 0; i < _subresource_count; i++) {')
                print('                void* _pData = NULL;')
                print('                _resource_wrap->Map(i, NULL, &_pData);')
                print('            }') 
                print('        }') 
                print('    }')

            if method.name in ('CopyTileMappings', 'UpdateTileMappings'):
                # Extract these out here as we need to potentially update the VA.
                if method.name == 'CopyTileMappings':
                    resource_name = 'pDstResource_original'
                else:
                    resource_name = 'pResource_original'
                print('    D3D12_RESOURCE_DESC _desc = %s->m_pInstance->GetDesc();' % resource_name)
                print('    if (_desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)')
                print('        %s->m_FakeAddress = g_D3D12AddressSlabs.RegisterSlab(%s->m_pInstance->GetGPUVirtualAddress());' % (resource_name, resource_name))

    def traceFunctionImpl(self, function):
        if function.name == 'DXGID3D10CreateDevice':
            self.implementDXGID3D10CreateDevice(function)
            return
        DllTracer.traceFunctionImpl(self, function)

    def implementDXGID3D10CreateDevice(self, function):
        # This is an undocumented function, called by d3d10.dll/d3d10core.dll.
        #
        # On Windows it takes 6 arguments (modern versions are just a stub that
        # returns E_NOTIMPL), which is what we trace/unwrap.
        #
        # But WINE's version takes 7 arguments -- the number of feature levels
        # follows the pointer to them, pushing the output device pointer to the
        # 7th argument -- and its d3d10core.dll passes the d3d11.dll it loaded
        # (which resolves to our wrapper, which doesn't export
        # D3D11CoreCreateDevice) so that DXGI can look up D3D11CoreCreateDevice
        # in it.  Because the number of arguments differs, which __stdcall can't
        # cope with on 32-bit, when running under WINE tail-jump to the real
        # function (with the module replaced by the real d3d11.dll), leaving the
        # stack as the caller set it up.  On arm64 all the arguments are passed
        # in registers, so a C function taking WINE's 7 can forward them.
        print(r'extern "C" PRIVATE')
        print(r'HRESULT __stdcall DXGID3D10CreateDeviceImpl(HMODULE hModule, IDXGIFactory * pFactory, IDXGIAdapter * pAdapter, UINT Flags, const IUnknown * pUnknown, void * * ppDevice) {')
        print(r'    WrapIDXGIFactory::_unwrap(__FUNCTION__, &pFactory);')
        print(r'    WrapIDXGIAdapter::_unwrap(__FUNCTION__, &pAdapter);')
        print(r'    return _DXGID3D10CreateDevice(hModule, pFactory, pAdapter, Flags, pUnknown, ppDevice);')
        print(r'}')
        print()
        print(r'#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__) || defined(__aarch64__))')
        print(r'extern "C" { HMODULE DXGID3D10CreateDeviceModule __attribute__((used)) = NULL; }')
        print(r'')
        print(r'// Returns the real function if running under WINE, or NULL otherwise.')
        print(r'extern "C" PRIVATE')
        print(r'void * __cdecl DXGID3D10CreateDeviceResolve(void) {')
        print(r'    static void * const pfn = []() -> void * {')
        print(r'        HMODULE hNtDll = GetModuleHandleA("ntdll.dll");')
        print(r'        if (!hNtDll || !GetProcAddress(hNtDll, "wine_get_version")) {')
        print(r'            return nullptr;')
        print(r'        }')
        print(r'        DXGID3D10CreateDeviceModule = g_modD3D11.getModule();')
        print(r'        return reinterpret_cast<void *>(g_modDXGI.getProcAddress("DXGID3D10CreateDevice"));')
        print(r'    }();')
        print(r'    return pfn;')
        print(r'}')
        print(r'')
        print(r'#  define ASM_STR_(x) #x')
        print(r'#  define ASM_STR(x) ASM_STR_(x)')
        print(r'#  define ASM_SYM(name) ASM_STR(__USER_LABEL_PREFIX__) #name')
        print(r'#  if defined(__aarch64__)')
        print(r'// The 6th argument is ppDevice on Windows, but FeatureLevelCount on WINE.')
        print(r'extern "C" PUBLIC')
        print(r'HRESULT WINAPI DXGID3D10CreateDevice(HMODULE hModule, IDXGIFactory * pFactory, IDXGIAdapter * pAdapter, UINT Flags, const void * pUnknown, void * pArg5, void * * ppDevice) {')
        print(r'    void *pfn = DXGID3D10CreateDeviceResolve();')
        print(r'    if (pfn) {')
        print(r'        typedef HRESULT (WINAPI *PFN_WINE)(HMODULE, IDXGIFactory *, IDXGIAdapter *, UINT, const void *, UINT, void **);')
        print(r'        return reinterpret_cast<PFN_WINE>(pfn)(DXGID3D10CreateDeviceModule, pFactory, pAdapter, Flags, pUnknown, static_cast<UINT>(reinterpret_cast<UINT_PTR>(pArg5)), ppDevice);')
        print(r'    }')
        print(r'    return DXGID3D10CreateDeviceImpl(hModule, pFactory, pAdapter, Flags, static_cast<const IUnknown *>(pUnknown), static_cast<void * *>(pArg5));')
        print(r'}')
        print(r'#  elif defined(__x86_64__)')
        print(r'asm(')
        print(r'    ".text\n"')
        print(r'    ".globl " ASM_SYM(DXGID3D10CreateDevice) "\n"')
        print(r'    ASM_SYM(DXGID3D10CreateDevice) ":\n"')
        print(r'    // Preserve the register arguments across the call')
        print(r'    "    pushq %rcx\n"')
        print(r'    "    pushq %rdx\n"')
        print(r'    "    pushq %r8\n"')
        print(r'    "    pushq %r9\n"')
        print(r'    "    subq $40, %rsp\n"')
        print(r'    "    call " ASM_SYM(DXGID3D10CreateDeviceResolve) "\n"')
        print(r'    "    addq $40, %rsp\n"')
        print(r'    "    popq %r9\n"')
        print(r'    "    popq %r8\n"')
        print(r'    "    popq %rdx\n"')
        print(r'    "    popq %rcx\n"')
        print(r'    "    testq %rax, %rax\n"')
        print(r'    "    jz 1f\n"')
        print(r'    "    movq " ASM_SYM(DXGID3D10CreateDeviceModule) "(%rip), %rcx\n"')
        print(r'    "    jmp *%rax\n"')
        print(r'    "1:  jmp " ASM_SYM(DXGID3D10CreateDeviceImpl) "\n"')
        print(r');')
        print(r'#  else')
        print(r'asm(')
        print(r'    ".text\n"')
        print(r'    ".globl " ASM_SYM(DXGID3D10CreateDevice) "\n"')
        print(r'    ASM_SYM(DXGID3D10CreateDevice) ":\n"')
        print(r'    "    call " ASM_SYM(DXGID3D10CreateDeviceResolve) "\n"')
        print(r'    "    testl %eax, %eax\n"')
        print(r'    "    jz 1f\n"')
        print(r'    "    movl " ASM_SYM(DXGID3D10CreateDeviceModule) ", %ecx\n"')
        print(r'    "    movl %ecx, 4(%esp)\n"')
        print(r'    "    jmp *%eax\n"')
        print(r'    "1:  jmp " ASM_SYM(DXGID3D10CreateDeviceImpl@24) "\n"')
        print(r');')
        print(r'#  endif')
        print(r'#else')
        print(r'extern "C" PUBLIC')
        print(r'HRESULT __stdcall DXGID3D10CreateDevice(HMODULE hModule, IDXGIFactory * pFactory, IDXGIAdapter * pAdapter, UINT Flags, const IUnknown * pUnknown, void * * ppDevice) {')
        print(r'    return DXGID3D10CreateDeviceImpl(hModule, pFactory, pAdapter, Flags, pUnknown, ppDevice);')
        print(r'}')
        print(r'#endif')
        print()

    def invokeFunction(self, function):
        if function.name.startswith('D3D12CreateDevice'):
            print(r'    _setup_event_hooking();')

        DllTracer.invokeFunction(self, function)

        if function.name == 'D3D12CreateDevice':
            self.hideUnsupportedInterfaces(function, function.name)

    def hideUnsupportedInterfaces(self, function, name):
        # The same arguments as Tracer.wrapArg() picks
        riids = [arg for arg in function.args if not arg.output and arg.type is REFIID]
        outs = [arg for arg in function.args if arg.output and isinstance(arg.type, stdapi.Pointer) and isinstance(arg.type.type, stdapi.ObjPointer)]
        if not riids or not outs:
            return
        assert str(function.type) == 'HRESULT'
        print(r'    if (SUCCEEDED(_result) && _hideUnsupportedInterface("%s", %s, %s)) {' % (name, riids[-1].name, outs[-1].name))
        print(r'        _result = E_NOINTERFACE;')
        print(r'    }')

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

    def invokeMethod(self, interface, base, method):
        if method.name == 'CreateBuffer':
            if interface.name.startswith('ID3D11'):
                print(r'    D3D11_SUBRESOURCE_DATA initialData;')
            else:
                print(r'    D3D10_SUBRESOURCE_DATA initialData;')
            print(r'    if (!pInitialData) {')
            print(r'        pInitialData = &initialData;')
            print(r'        _initialBufferAlloc(pDesc, &initialData);')
            print(r'    }')

        for arg in method.args:
            self.lookupDescriptor(arg, d3d12.D3D12_CPU_DESCRIPTOR_HANDLE, 'LookupCPUDescriptorHandle')
            self.lookupDescriptor(arg, d3d12.D3D12_GPU_DESCRIPTOR_HANDLE, 'LookupGPUDescriptorHandle')

            if arg.type is d3d12.D3D12_GPU_VIRTUAL_ADDRESS:
                print(r'    %s = g_D3D12AddressSlabs.LookupSlab(%s);' % (arg.name, arg.name))

        if interface.name.startswith('ID3D12'):
            if method.name == 'SetEventOnCompletion':
                print('     if (hEvent != nullptr)')
                print('     {')
                print('         std::unique_lock<std::mutex> lock{ g_D3D12FenceEventSetMutex };')
                print('         auto _fence_event_iter = g_D3D12FenceEventSet.find(hEvent);')
                print('         if (_fence_event_iter == g_D3D12FenceEventSet.end())')
                print('             g_D3D12FenceEventSet.insert(hEvent);')
                print('     }')

            if method.name == 'SetEventOnMultipleFenceCompletion':
                print('     assert(FALSE);')

            if method.name == 'IASetVertexBuffers':
                # TODO(Josh): MAKE THIS AUTOGEN
                print('    D3D12_VERTEX_BUFFER_VIEW _real_views[D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT];')
                print('    if (pViews != nullptr) {')
                print('        for (UINT i = 0; i < NumViews; i++) {')
                print('            _real_views[i] = pViews[i];')
                print('            _real_views[i].BufferLocation = g_D3D12AddressSlabs.LookupSlab(_real_views[i].BufferLocation);')
                print('        }')
                print('        pViews = _real_views;')
                print('    }')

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
                print('    for (UINT i = 0; i < Count; i++) {')
                print('         D3D12_WRITEBUFFERIMMEDIATE_PARAMETER _param = pParams[i];')
                print('         _param.Dest = g_D3D12AddressSlabs.LookupSlab(_param.Dest);')
                print('        _this->WriteBufferImmediate(1, &_param, &pModes[i]);')
                print('    }')

            if method.name in createCommittedResourceMethods:
                print('    D3D12_HEAP_PROPERTIES _heap_properties = *pHeapProperties;')
                print('    if (pHeapProperties->Type == D3D12_HEAP_TYPE_UPLOAD)')
                print('        HeapFlags |= D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH;')
                print('    if (pHeapProperties->Type == D3D12_HEAP_TYPE_CUSTOM) {')
                # Enable WRITE_WATCH for the resource
                print('        if (pHeapProperties->CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE || pHeapProperties->CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_BACK)')
                print('            HeapFlags |= D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH;')
                print('    }')
                print('    pHeapProperties = &_heap_properties;')

            if method.name in ('CreateHeap', 'CreateHeap1'):
                print('    D3D12_HEAP_DESC _heap_desc = *pDesc;')
                print('    if (_heap_desc.Properties.Type == D3D12_HEAP_TYPE_UPLOAD)')
                print('        _heap_desc.Flags |= D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH;')
                print('    if (_heap_desc.Properties.Type == D3D12_HEAP_TYPE_CUSTOM) {')
                # Enable WRITE_WATCH for the resource
                print('        if (_heap_desc.Properties.CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE || _heap_desc.Properties.CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_BACK)')
                print('            _heap_desc.Flags |= D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH;')
                print('    }')
                print('    pDesc = &_heap_desc;')

        if method.name != 'WriteBufferImmediate':
            DllTracer.invokeMethod(self, interface, base, method)

        if interface.name.startswith(('ID3D12', 'IDXGISwapChain')):
            self.hideUnsupportedInterfaces(method, interface.name + '::' + method.name)

        if interface.name.startswith('ID3D12'):
            if method.name == 'GetHeapProperties':
                # Hide write watch from the application
                print('    if (pHeapFlags)')
                print('        *pHeapFlags &= ~D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH;')

            # Disable raytracing (we don't support that right now.)
            # Needs GPU VAs in buffers and such.
            if method.name == 'CheckFeatureSupport':
                print('    if (Feature == D3D12_FEATURE_D3D12_OPTIONS5) {')
                print('        reinterpret_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS5*>(pFeatureSupportData)->RaytracingTier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;')
                print('    }')
                # Work graphs need state objects too.
                print('    if (SUCCEEDED(_result) && Feature == D3D12_FEATURE_D3D12_OPTIONS21) {')
                # D3D12_FEATURE_DATA_D3D12_OPTIONS21::WorkGraphsTier = D3D12_WORK_GRAPHS_TIER_NOT_SUPPORTED,
                # which mingw-w64 13 lacks.
                print('        *static_cast<UINT *>(pFeatureSupportData) = 0;')
                print('    }')

        # When D2D is used on top of WARP software rasterizer it seems to do
        # most of its rendering via the undocumented and opaque IWarpPrivateAPI
        # interface.  Although hiding this interface will affect behavior,
        # there's little point in traces that use it, as they lack enough
        # information to replay correctly.
        #
        # Returning E_NOINTERFACE when for IID_IWarpPrivateAPI matches what
        # happens when D2D is used with drivers other than WARP.
        if method.name == 'QueryInterface':
            print(r'    if (_result == S_OK && riid == IID_IWarpPrivateAPI && ppvObj && *ppvObj) {')
            print(r'        static_cast<IUnknown *>(*ppvObj)->Release();')
            print(r'        *ppvObj = nullptr;')
            print(r'        _result = E_NOINTERFACE;')
            print(r'        os::log("apitrace: warning: hiding IWarpPrivateAPI interface\n");')
            print(r'    }')

        if interface.name.startswith('ID3D11Device') and method.name == 'CheckFeatureSupport':
            print(r'    if (FORCE_D3D_FEATURE_LEVEL_11_0 &&')
            print(r'        _result == S_OK &&')
            print(r'        Feature >= D3D11_FEATURE_D3D11_OPTIONS) {')
            print(r'        ZeroMemory(pFeatureSupportData, FeatureSupportDataSize);')
            print(r'    }')

        if method.name == 'CheckMultisampleQualityLevels':
            print(r'    if (FORCE_D3D_FEATURE_LEVEL_11_0 &&')
            print(r'        _result == S_OK &&')
            print(r'        pNumQualityLevels && *pNumQualityLevels > 1) {')
            print(r'        *pNumQualityLevels = 1;')
            print(r'    }')

        # Ensure buffers are initialized, otherwise we can fail to detect
        # changes when uninitialized data matches what the app wrote.
        if method.name == 'CreateBuffer':
            print(r'    if (pInitialData == &initialData) {')
            print(r'        _initialBufferFree(&initialData);')
            print(r'    }')


# Newest versions of the Direct3D 12 interfaces which have new versions often.
# Those missing from the specs are hidden from the application.
newestInterfaces = [
    ('ID3D12CommandQueue', 1),
    ('ID3D12Device', 17),
    ('ID3D12GraphicsCommandList', 13),
    ('ID3D12Resource', 3),
]


def defineHideUnsupportedInterface(api):
    supported = [interface.name for interface in api.getAllInterfaces()]
    names = [name + str(version) for name, newest in newestInterfaces for version in range(1, newest + 1)]
    names = [name for name in names if name not in supported]

    # The application would get the real object, instead of our wrapper.  Its
    # calls would be missing from the trace, and mixing its objects with
    # wrapped ones would crash.  Applications must cope with runtimes that
    # lack the newest interfaces, so pretend this is one.
    print(r'static bool')
    print(r'_hideUnsupportedInterface(const char *entryName, REFIID riid, void **ppvObj)')
    print(r'{')
    print(r'    if (!ppvObj || !*ppvObj) {')
    print(r'        return false;')
    print(r'    }')
    print(r'    if (%s) {' % ' && '.join('riid != IID_%s' % name for name in names))
    print(r'        return false;')
    print(r'    }')
    print(r'    static_cast<IUnknown *>(*ppvObj)->Release();')
    print(r'    *ppvObj = nullptr;')
    print(r'    os::log("apitrace: warning: %s: hiding unsupported %s interface\n", entryName, getGuidName(riid));')
    print(r'    return true;')
    print(r'}')
    print()


if __name__ == '__main__':
    print(r'#include "guids_defs.hpp"')
    print(r'#include "guids.hpp"')
    print()
    print(r'#include "trace_writer_local.hpp"')
    print(r'#include "os.hpp"')
    print()
    print(r'#include "dxgitrace.hpp"')
    print()

    print('#include <set>')

    # TODO: Expose this via a runtime option
    print('#define FORCE_D3D_FEATURE_LEVEL_11_0 0')

    print('_D3D12_DESCRIPTOR_TRACER g_D3D12DescriptorSlabs;')
    print('_D3D12_ADDRESS_SLAB_TRACER<D3D12_GPU_VIRTUAL_ADDRESS> g_D3D12AddressSlabs;')

    print('std::recursive_mutex g_D3D12AddressMappingsMutex;')
    print('std::map<SIZE_T, std::map<UINT, _D3D12_MAP_DESC>> g_D3D12AddressMappings;')

    print('std::set<HANDLE> g_D3D12FenceEventSet;')
    print('std::mutex g_D3D12FenceEventSetMutex;')

    print('std::mutex g_D3D12FenceOrderingMutex;')

    api = API()
    api.addModule(dxgi.dxgi)
    api.addModule(d3d10.d3d10)
    api.addModule(d3d10.d3d10_1)
    api.addModule(d3d11.d3d11)
    api.addModule(d3d12.d3d12)
    api.addModule(dcomp.dcomp)
    api.addModule(d3d9.d3dperf)

    defineHideUnsupportedInterface(api)

    tracer = D3DCommonTracer()
    tracer.traceApi(api)
