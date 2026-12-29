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

// Git commit the translations are fetched at (functions.js I18N_REF): the build's commit, published by the release / nightly.
// "main" when the translations differ from that commit (uncommitted websrc/json changes) or there is no git; XZG_I18N_REF overrides
function i18nRefValue() {
  if (process.env.XZG_I18N_REF) return process.env.XZG_I18N_REF;
  const { execSync } = require("node:child_process");
  try {
    const o = { cwd: "../..", encoding: "utf8", stdio: ["ignore", "pipe", "ignore"] };
    const sha = execSync("git rev-parse HEAD", o).trim();
    return execSync("git status --porcelain -- websrc/json", o).trim() ? "main" : sha;
  } catch (e) {
    return "main";
  }
}
function i18nRef() {
  const ref = i18nRefValue();
  return new Transform({
    objectMode: true,
    transform(f, enc, cb) {
      if (f.basename === "functions.js") f.contents = Buffer.from(f.contents.toString().split("__XZG_I18N_REF__").join(ref));
      cb(null, f);
    },
  });
}

function scriptsgz() {
  return gulp
    .src("../../websrc/js/*.js")
    .pipe(i18nRef())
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

function jsongz() {
  return gulp
    .src("../../websrc/json/en.json") // only English in the FS; the browser fetches the others from GitHub (docs/I18N.md)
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
