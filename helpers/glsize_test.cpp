/* Pixel upload footprints must include the GLES2 half-float token. */

#include "gtest/gtest.h"
#include "glproc.hpp"
#include "glsize.hpp"

static void APIENTRY
getInteger(GLenum pname, GLint *value)
{
    *value = pname == GL_UNPACK_ALIGNMENT ? 1 : 0;
}

PFN_GLGETINTEGERV _glGetIntegerv = getInteger;

TEST(glsize, half_float_oes_upload_footprint)
{
    EXPECT_EQ(8u, _gl_type_size(GL_HALF_FLOAT_OES, 4));
    EXPECT_EQ(280u, _gl_image_size(GL_RGBA, GL_HALF_FLOAT_OES, 7, 5, 1, false));
    EXPECT_EQ(840u, _gl_image_size(GL_RGBA, GL_HALF_FLOAT_OES, 7, 5, 3, false));
    EXPECT_EQ(_gl_image_size(GL_RGBA, GL_HALF_FLOAT, 7, 5, 3, false),
              _gl_image_size(GL_RGBA, GL_HALF_FLOAT_OES, 7, 5, 3, false));
}

TEST(glsize, utf16_surrogate_pairs)
{
    // U+1F600, U+20000, 'A'
    const GLushort text[] = {0xD83D, 0xDE00, 0xD840, 0xDC00, 'A'};
    EXPECT_EQ(sizeof text, bytesOfSequence(3, GL_UTF16_NV, text));
}

TEST(glsize, large_array_pointer)
{
    if (sizeof(size_t) > 4) {
        EXPECT_EQ(3000000016ull, _glArrayPointer_size(4, GL_FLOAT, 1000, 3000001));
    }
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
