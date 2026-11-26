#include "streaming/UploadValidator.hpp"

#include <string>

#include <gtest/gtest.h>

namespace tecflix::streaming {

TEST(UploadValidatorTest, AcceptsUserIdsAtBothLengthBoundaries) {
    EXPECT_TRUE(UploadValidator::isValidUserId("a"));
    EXPECT_TRUE(UploadValidator::isValidUserId(std::string(49, 'u')));
}

TEST(UploadValidatorTest, RejectsInvalidUserIds) {
    EXPECT_FALSE(UploadValidator::isValidUserId(""));
    EXPECT_FALSE(UploadValidator::isValidUserId(std::string(50, 'u')));
    EXPECT_FALSE(UploadValidator::isValidUserId("user%2Fname"));
    EXPECT_FALSE(UploadValidator::isValidUserId("user/name"));
    EXPECT_FALSE(UploadValidator::isValidUserId("user name"));
    EXPECT_FALSE(UploadValidator::isValidUserId("user\\name"));
}

TEST(UploadValidatorTest, NormalizesAndChecksTheExtensionWhitelist) {
    EXPECT_EQ(UploadValidator::extractExtension("clip.MP4"), ".mp4");
    EXPECT_TRUE(UploadValidator::isAllowedExtension(".mp4"));
    EXPECT_TRUE(UploadValidator::isAllowedExtension(".webm"));
    EXPECT_TRUE(UploadValidator::isAllowedExtension(".mov"));
    EXPECT_TRUE(UploadValidator::isAllowedExtension(".mkv"));
    EXPECT_FALSE(UploadValidator::isAllowedExtension(".avi"));

    const UploadValidator validator(100);
    EXPECT_EQ(validator.checkExtension("clip.MP4"), UploadError::None);
    EXPECT_EQ(validator.checkExtension("clip.avi"), UploadError::UnsupportedExtension);
    EXPECT_EQ(validator.checkExtension("clip"), UploadError::UnsupportedExtension);
}

TEST(UploadValidatorTest, ChecksContentLengthBeforeParsingTheBody) {
    const UploadValidator validator(100);

    EXPECT_EQ(validator.checkContentLength(""), UploadError::LengthRequired);
    EXPECT_EQ(validator.checkContentLength("not-a-number"), UploadError::LengthRequired);
    EXPECT_EQ(validator.checkContentLength("101"), UploadError::PayloadTooLarge);
    EXPECT_EQ(validator.checkContentLength("100"), UploadError::None);
    EXPECT_EQ(UploadValidator::httpStatusFor(UploadError::LengthRequired), 411);
    EXPECT_EQ(UploadValidator::httpStatusFor(UploadError::PayloadTooLarge), 413);
}

TEST(UploadValidatorTest, ParsesExactlyOneNamedFilePartAndIgnoresOtherFields) {
    const std::string contentType = "multipart/form-data; boundary=unit-boundary";
    const std::string body =
        "--unit-boundary\r\n"
        "Content-Disposition: form-data; name=\"title\"\r\n\r\n"
        "ignored\r\n"
        "--unit-boundary\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"clip.MP4\"\r\n"
        "Content-Type: application/octet-stream\r\n\r\n"
        "video-bytes\r\n"
        "--unit-boundary--\r\n";

    const FilePartParse parsed = UploadValidator::parseFilePart(contentType, body);

    ASSERT_FALSE(parsed.malformed);
    ASSERT_EQ(parsed.filePartCount, 1);
    EXPECT_EQ(parsed.filename, "clip.MP4");
    EXPECT_EQ(parsed.content, "video-bytes");
}

TEST(UploadValidatorTest, ParsesSemicolonsInsideQuotedMultipartParameters) {
    const std::string contentType = "multipart/form-data; boundary=unit-boundary";
    const std::string body =
        "--unit-boundary\r\n"
        "Content-Disposition: form-data; name=\"file\"; "
        "filename=\"trip; coast.MP4\"\r\n\r\n"
        "video-bytes\r\n"
        "--unit-boundary--\r\n";

    const FilePartParse parsed = UploadValidator::parseFilePart(contentType, body);

    ASSERT_FALSE(parsed.malformed);
    ASSERT_EQ(parsed.filePartCount, 1);
    EXPECT_EQ(parsed.filename, "trip; coast.MP4");
    EXPECT_EQ(UploadValidator(100).checkExtension(parsed.filename), UploadError::None);
    EXPECT_EQ(parsed.content, "video-bytes");
}

TEST(UploadValidatorTest, DecodesEscapedQuotesAndBackslashesInQuotedParameters) {
    const std::string filename = "trip; coast\"final\\cut.MP4";
    const std::string disposition =
        "Content-Disposition: form-data; name=\"file\"; filename=\"trip\\; "
        "coast\\\"final\\\\cut.MP4\"";
    const std::string body =
        "--b\r\n" + disposition + "\r\n\r\n" + std::string("\0\x01\xff", 3) +
        "\r\n--b--\r\n";

    const FilePartParse parsed = UploadValidator::parseFilePart(
        "multipart/form-data; boundary=b", body);

    ASSERT_FALSE(parsed.malformed);
    ASSERT_EQ(parsed.filePartCount, 1);
    EXPECT_EQ(parsed.filename, filename);
    EXPECT_EQ(parsed.content, std::string("\0\x01\xff", 3));
}

TEST(UploadValidatorTest, RejectsUnterminatedQuotedMultipartParameter) {
    const std::string body =
        "--b\r\nContent-Disposition: form-data; name=\"file\"; "
        "filename=\"clip.mp4\r\n\r\nx\r\n--b--\r\n";

    const FilePartParse parsed = UploadValidator::parseFilePart(
        "multipart/form-data; boundary=b", body);

    EXPECT_EQ(UploadValidator(100).checkFilePart(parsed),
              UploadError::InvalidMultipart);
}

TEST(UploadValidatorTest, PreservesBinaryBytesThatContainBoundaryPrefixes) {
    const UploadValidator validator(100);
    std::string content = "before\r\n--bXinside";
    content.push_back('\0');
    content += "after";
    const std::string body =
        "--b\r\nContent-Disposition: form-data; name=\"file\"; filename=\"clip.mp4\"\r\n"
        "\r\n" +
        content + "\r\n--b--\r\n";

    const FilePartParse parsed =
        UploadValidator::parseFilePart("multipart/form-data; boundary=b", body);

    ASSERT_EQ(validator.checkFilePart(parsed), UploadError::None);
    EXPECT_EQ(parsed.content, content);
}

TEST(UploadValidatorTest, RejectsMissingDuplicateEmptyAndMalformedFileParts) {
    const std::string contentType = "multipart/form-data; boundary=b";
    const FilePartParse missing = UploadValidator::parseFilePart(
        contentType,
        "--b\r\nContent-Disposition: form-data; name=\"title\"\r\n\r\nx\r\n--b--");
    const FilePartParse empty = UploadValidator::parseFilePart(
        contentType,
        "--b\r\nContent-Disposition: form-data; name=\"file\"; filename=\"x.mp4\"\r\n\r\n\r\n--b--");
    const FilePartParse missingFilename = UploadValidator::parseFilePart(
        contentType,
        "--b\r\nContent-Disposition: form-data; name=\"file\"\r\n\r\nx\r\n--b--");
    const std::string onePart =
        "--b\r\nContent-Disposition: form-data; name=\"file\"; filename=\"x.mp4\"\r\n\r\nx\r\n";
    const FilePartParse duplicate = UploadValidator::parseFilePart(
        contentType, onePart + "--b\r\nContent-Disposition: form-data; name=\"file\"; filename=\"y.mp4\"\r\n\r\ny\r\n--b--");
    const FilePartParse malformed =
        UploadValidator::parseFilePart("application/json", "{}");
    const UploadValidator validator(100);

    EXPECT_EQ(validator.checkFilePart(missing), UploadError::InvalidMultipart);
    EXPECT_EQ(validator.checkFilePart(empty), UploadError::InvalidMultipart);
    EXPECT_EQ(validator.checkFilePart(missingFilename), UploadError::InvalidMultipart);
    EXPECT_EQ(duplicate.filePartCount, 2);
    EXPECT_EQ(validator.checkFilePart(duplicate), UploadError::InvalidMultipart);
    EXPECT_EQ(validator.checkFilePart(malformed), UploadError::InvalidMultipart);
}

TEST(UploadValidatorTest, AppliesAuthoritativeLimitToActualFileSize) {
    const UploadValidator validator(5);

    EXPECT_EQ(validator.checkFileSize(5), UploadError::None);
    EXPECT_EQ(validator.checkFileSize(6), UploadError::PayloadTooLarge);
    EXPECT_EQ(UploadValidator::httpStatusFor(UploadError::InvalidUserId), 400);
    EXPECT_STREQ(UploadValidator::errorNameFor(UploadError::UnsupportedExtension),
                 "unsupported_extension");
}

} // namespace tecflix::streaming
