var gulp = require("gulp");
var concat = require("gulp-concat");
var gzip = require("gulp-gzip");
var uglify = require("gulp-uglify");
const jsonminify = require("gulp-jsonminify");

const { Transform } = require("node:stream");
const postcss = require("postcss");
const cssnanoPreset = require("cssnano");
const { minify: minifyHtml } = require("html-minifier-terser");

// Minifiers used directly: the gulp-cssnano / gulp-htmlmin wrappers are unmaintained and pull vulnerable packages
function textTransform(fn) {
  return new Transform({
    objectMode: true,
    transform(file, _enc, done) {
      Promise.resolve(fn(file.contents.toString("utf8"), file.path)).then((out) => {
        file.contents = Buffer.from(out);
        done(null, file);
      }, done);
    },
  });
}
const cssnano = () =>
  textTransform(async (css, from) => (await postcss([cssnanoPreset()]).process(css, { from })).css);
const htmlmin = (options) => textTransform((html) => minifyHtml(html, options));

function stylesConcat() {
  return gulp
    .src(["../../websrc/css/custom.css", "../../websrc/css/bootstrap.min.css"])
    .pipe(
      concat({
        path: "style.css",
        stat: {
          mode: 0o666,
        },
      })
    )
    .pipe(cssnano())
    .pipe(gulp.dest("../../websrc/min/css/"))
    .pipe(
      gzip({
        append: true,
      })
    )
    .pipe(gulp.dest("../../fs_data/css/"));
}

// Vendor branding css (loaded on demand via hwState.css), kept out of the main bundle
function vendorCss() {
  return gulp
    .src("../../websrc/css/vendors/*.css")
    .pipe(cssnano())
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/css/vendors/"));
}

function scriptsgz() {
  return gulp
    .src("../../websrc/js/*.js")
    .pipe(uglify({ output: { comments: /@license/ } })) // keep vendor license headers marked @license
    .pipe(gulp.dest("../../websrc/min/js/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/js/"));
}

function imggz() {
  return gulp
    .src("../../websrc/img/**/*.*", { encoding: false }) // binary files
    .pipe(
      gzip({
        append: true,
      })
    )
    .pipe(gulp.dest("../../fs_data/img/"));
}

function htmlgz() {
  return gulp
    .src("../../websrc/html/*.html")
    .pipe(htmlmin({ collapseWhitespace: true, removeComments: true, removeRedundantAttributes: true }))
    .pipe(gulp.dest("../../websrc/min/html/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/html/"));
}

// Temporary (4 MB littlefs partition is full since the complete translations, PR #299): these languages are not put
// into the web FS image. Sources stay in websrc/json/ and in the i18n checks; keep in sync with FS_EXCLUDED_LANGS in
// websrc/js/functions.js. Remove both lists when the FS has room again.
const FS_EXCLUDED_LANGS = ["hu", "tr", "cz", "pl"];

function jsongz() {
  return gulp
    .src(["../../websrc/json/*.json", ...FS_EXCLUDED_LANGS.map((l) => `!../../websrc/json/${l}.json`)])
    .pipe(jsonminify())
    .pipe(gulp.dest("../../websrc/min/json/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/json/"));
}

// Board table is read by the firmware, so it is minified but not gzipped
function boards() {
  return gulp.src("../../websrc/boards/boards.json").pipe(jsonminify()).pipe(gulp.dest("../../fs_data/"));
}

const styleTasks = gulp.series(stylesConcat, vendorCss);
const scriptTasks = gulp.series(scriptsgz);
const imgTasks = gulp.series(imggz);
const htmlTasks = gulp.series(htmlgz);
const jsonTasks = gulp.series(jsongz);

exports.xzg = gulp.parallel(styleTasks, scriptTasks, imgTasks, htmlTasks, jsonTasks, boards);
