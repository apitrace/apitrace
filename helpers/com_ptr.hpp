/**************************************************************************
 *
 * Copyright 2014-2021 VMware, Inc.
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 **************************************************************************/

#pragma once


#include <assert.h>

#include <wrl/client.h>


using Microsoft::WRL::ComPtr;


/*
 * Simple smart pointer template for COM interfaces.
 *
 * DEPRECATED: Use Microsoft::WRL::ComPtr instead.
 *
 * See https://github.com/Microsoft/DirectXTK/wiki/ComPtr
 */
template< typename T >
class com_ptr : public Microsoft::WRL::ComPtr< T >
{
public:
    com_ptr(void)
    {
    }

    [[deprecated]]
    com_ptr(T *_p)
    {
#ifdef __MINGW32__
        // Avoid https://sourceforge.net/p/mingw-w64/bugs/892/
        *this->GetAddressOf() = _p;
#else
        Attach(_p);
#endif
    }

    // Used when initializing
    T **
    operator & () {
        assert(this->Get() == nullptr);
        return this->ReleaseAndGetAddressOf();
    }

    operator bool() const {
        return this->Get() != nullptr;
    }

    // Implict cast to T*
    operator T * () const {
        return this->Get();
    }

    com_ptr &
    operator = (T *q) {
        *static_cast<Microsoft::WRL::ComPtr<T> *>(this) = q;
        return *this;
    }

    com_ptr(const com_ptr &) = delete;
    com_ptr & operator= (const com_ptr &) = delete;
};
