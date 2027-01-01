var gulp = require("gulp");
var concat = require("gulp-concat");
var gzip = require("gulp-gzip");
var uglify = require("gulp-uglify");
const jsonminify = require("gulp-jsonminify");

const { Transform } = require("node:stream");

// Smallest output: on the 4 MB web FS a few dozen bytes decide whether a file takes one more 4 KiB block
const GZIP = { append: true, gzipOptions: { level: 9, memLevel: 7 } };
const postcss = require("postcss");
const cssnanoPreset = require("cssnano");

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
// No HTML minifier package: gzip does the work, we only drop comments and indentation (not inside pre/textarea/script/style)
const htmlmin = () =>
  textTransform((html) =>
    html
      .split(/(<(?:pre|textarea|script|style)\b[\s\S]*?<\/(?:pre|textarea|script|style)>)/i)
      .map((part, i) => (i % 2 ? part : part.replace(/<!--[\s\S]*?-->/g, "").replace(/\s*\n\s*/g, "\n")))
      .join("")
  );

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
      gzip(GZIP)
    )
    .pipe(gulp.dest("../../fs_data/css/"));
}

// Vendor branding css (loaded on demand via hwState.css), kept out of the main bundle
function vendorCss() {
  return gulp
    .src("../../websrc/css/vendors/*.css")
    .pipe(cssnano())
    .pipe(gzip(GZIP))
    .pipe(gulp.dest("../../fs_data/css/vendors/"));
}

// The FS image has one language file, json/lang.json.gz = English; the firmware replaces it with the chosen language (docs/I18N.md)
function asLangFile() {
  return new Transform({
    objectMode: true,
    transform(f, enc, cb) {
      f.basename = "lang.json";
      cb(null, f);
    },
  });
}

function scriptsgz() {
  return gulp
    .src("../../websrc/js/*.js")
    .pipe(uglify({ output: { comments: /@license/ } })) // keep vendor license headers marked @license
    .pipe(gulp.dest("../../websrc/min/js/"))
    .pipe(gzip(GZIP))
    .pipe(gulp.dest("../../fs_data/js/"));
}

function imggz() {
  return gulp
    .src("../../websrc/img/**/*.*", { encoding: false }) // binary files
    .pipe(
      gzip(GZIP)
    )
    .pipe(gulp.dest("../../fs_data/img/"));
}

function htmlgz() {
  return gulp
    .src("../../websrc/html/*.html")
    .pipe(htmlmin())
    .pipe(gulp.dest("../../websrc/min/html/"))
    .pipe(gzip(GZIP))
    .pipe(gulp.dest("../../fs_data/html/"));
}

function jsongz() {
  return gulp
    .src("../../websrc/json/en.json") // English only, as json/lang.json (the firmware downloads the chosen language over it)
    .pipe(jsonminify())
    .pipe(asLangFile())
    .pipe(gulp.dest("../../websrc/min/json/"))
    .pipe(gzip(GZIP))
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
