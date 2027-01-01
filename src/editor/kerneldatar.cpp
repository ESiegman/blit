// R's side of the data kernels and blit share (kerneldata.hpp): given to a
// Jupyter kernel of R's.
#include "kerneldata.hpp"

namespace blit {

namespace {
// clang-format off
const char kR[] = R"R(
local({
b <- new.env(parent = globalenv())
local({
    grids <- list()     # frames shown in blit's table view, by their ids
    bound <- list()     # names given a buffer's rows: the value, and the buffer
    engine <- NULL      # DuckDB's connection: its own tables last as long as the kernel
    NULLS <- c("", "NULL", "null", "NaN", "nan", "NA")

    is_frame <- function(v) is.data.frame(v) || inherits(v, "ArrowTabular")
    lacks <- function(packages) Filter(function(p) !requireNamespace(p, quietly = TRUE), packages)
    variable <- function(name) if (exists(name, envir = globalenv(), inherits = FALSE)) get(name, envir = globalenv()) else NULL
    size_of <- function(v) if (is.data.frame(v)) sum(vapply(v, function(x) as.numeric(length(x)) * if (is.integer(x) || is.logical(x)) 4 else 8, 0)) else as.numeric(nrow(v)) * ncol(v) * 8
    buffer_of <- function(name, v) if (!is.null(bound[[name]]) && identical(bound[[name]]$value, v)) bound[[name]]$path else ""
    mapped <- function(path, frame) arrow::read_ipc_file(path, as_data_frame = frame, mmap = TRUE)

    # A buffer written whole, then put in place of the one of its name (who
    # has that mapped keeps it). In the next folder where the first is full.
    put <- function(name, into, write) {
        name <- gsub("[^[:alnum:]_-]", "_", name)
        if (!length(into)) into <- list(tempdir())
        for (k in seq_along(into)) {
            part <- file.path(into[[k]], paste0(".", name, ".", Sys.getpid()))
            failed <- tryCatch({ write(part); NULL }, error = function(e) e, interrupt = function(e) simpleError("interrupted"))
            if (is.null(failed)) {
                path <- file.path(into[[k]], paste0(name, ".arrow"))
                file.rename(part, path)
                unlink(file.path(into[-k], paste0(name, ".arrow")))  # (an older one that fitted there)
                return(path)
            }
            unlink(part)
            if (k == length(into) || !grepl("No space left", conditionMessage(failed), fixed = TRUE)) stop(failed)
        }
    }
    # (One batch: a column is then one piece of memory to whoever maps it.)
    write_table <- function(v, path) {
        if (!inherits(v, "RecordBatch")) v <- arrow::as_record_batch(v)
        arrow::write_ipc_file(v, path, chunk_size = max(1, nrow(v)), compression = "uncompressed")
    }

    share <- function(msg) {
        v <- variable(msg$name)
        if (!is_frame(v)) stop(msg$name, " is no data frame")
        path <- buffer_of(msg$name, v)
        if (!nzchar(path)) {
            if (length(lacks("arrow"))) stop("sharing ", msg$name, " needs arrow")
            path <- put(msg$name, msg$into, function(part) write_table(v, part))
        }
        list(path = path)
    }

    # A name given a buffer's rows: its numbers are the buffer's own memory.
    bind <- function(msg) {
        if (length(lacks("arrow"))) stop(msg$name, " is not here: that needs arrow")
        v <- mapped(msg$path, TRUE)
        assign(msg$name, v, envir = globalenv())
        bound[[msg$name]] <<- list(value = v, path = msg$path)
        list()
    }

    tables <- function() if (is.null(engine)) character(0) else
        DBI::dbGetQuery(engine, "SELECT table_name FROM duckdb_tables() UNION ALL SELECT view_name FROM duckdb_views() WHERE NOT internal")[[1]]

    frames <- function(msg) {
        out <- list()
        for (name in unlist(msg$names)) {
            v <- variable(name)
            if (is_frame(v)) out[[name]] <- list(bytes = size_of(v), bound = nzchar(buffer_of(name, v)))
        }
        list(frames = if (length(out)) out else structure(list(), names = character(0)), tables = as.list(intersect(unlist(msg$names), tables())),
             missing = as.list(lacks(c("duckdb", "arrow", "DBI"))))
    }

    text <- function(v) {  # (a column's values as a cell's output shows them)
        if (is.double(v) && !is.object(v)) {
            s <- sub("[.]?0+$", "", sprintf("%.4f", v))
            odd <- !is.finite(v) | (v != 0 & (abs(v) < 1e-4 | abs(v) >= 1e15))
            whole <- is.finite(v) & v == trunc(v) & abs(v) < 1e15
            s[which(whole)] <- sprintf("%.0f", v[which(whole)])
            s[which(odd)] <- sprintf("%g", v[which(odd)])
        } else s <- if (is.logical(v)) tolower(texts(v)) else texts(v)
        s[is.na(v)] <- "NULL"
        as.list(s)
    }

    # The statements run in turn; the last one's rows, if it gives any, in a
    # buffer: all of them for a result with a name, `most` at most for one
    # without. What of them is shown under the cell: the first `show`.
    sql <- function(msg) {
        missing <- lacks(c("duckdb", "arrow", "DBI"))
        if (length(missing)) stop("SQL cells are run by DuckDB, in R. Missing: ", paste(missing, collapse = " and "), ". To install it: install.packages(c(", paste0("\"", missing, "\"", collapse = ", "), "))")
        if (is.null(engine)) engine <<- suppressMessages(DBI::dbConnect(duckdb::duckdb()))
        known <- tables()
        given <- character(0)
        arrows <- character(0)
        on.exit({
            for (n in given) try(duckdb::duckdb_unregister(engine, n), silent = TRUE)
            for (n in arrows) try(duckdb::duckdb_unregister_arrow(engine, n), silent = TRUE)
        })
        for (name in setdiff(unlist(msg$names), known)) {
            v <- if (!is.null(msg$shared[[name]])) mapped(msg$shared[[name]], FALSE) else variable(name)
            if (is.data.frame(v)) {
                duckdb::duckdb_register(engine, name, v)
                given <- c(given, name)
            } else if (is_frame(v)) {
                duckdb::duckdb_register_arrow(engine, name, v)
                arrows <- c(arrows, name)
            }
            rm(v)
        }
        for (statement in utils::head(msg$statements, -1)) DBI::dbExecute(engine, statement)
        last <- msg$statements[[length(msg$statements)]]
        if (isTRUE(msg$changes)) {
            n <- DBI::dbExecute(engine, last)
            return(if (isTRUE(msg$counts)) list(changed = n) else list())
        }
        if (grepl("^explain", last, ignore.case = TRUE)) return(list(text = paste(DBI::dbGetQuery(engine, last)[[2]], collapse = "\n")))
        named <- !is.null(msg$as) && nzchar(msg$as)
        said <- NULL
        none <- structure(class = c("none", "error", "condition"), list(message = "no rows", call = NULL))  # (SET and its like)
        path <- tryCatch(put(if (named) msg$as else paste0("cell-", format(msg$id, scientific = FALSE)), msg$into, function(part) {
            res <- DBI::dbSendQuery(engine, last, arrow = TRUE)
            on.exit(DBI::dbClearResult(res))
            reader <- duckdb::duckdb_fetch_record_batch(res)
            if (identical(names(reader$schema), "Success")) stop(none)
            if (named) {
                tab <- reader$read_table()
                said <<- list(rows = nrow(tab), cut = FALSE, head = tab$Slice(0, msg$show))
                write_table(tab, part)
                return()
            }
            out <- arrow::FileOutputStream$create(part)
            w <- arrow::RecordBatchFileWriter$create(out, reader$schema)
            rows <- 0
            cut <- FALSE
            top <- NULL
            while (!cut && !is.null(batch <- reader$read_next_batch())) {
                if (rows + batch$num_rows > msg$most) {
                    batch <- batch$Slice(0, msg$most - rows)
                    cut <- TRUE
                }
                if (is.null(top) || nrow(top) < msg$show) {
                    more <- arrow::as_arrow_table(batch$Slice(0, msg$show))
                    top <- if (is.null(top)) more else arrow::concat_tables(top, more)
                }
                if (batch$num_rows) w$write_batch(batch)
                rows <- rows + batch$num_rows
            }
            w$close()
            out$close()
            said <<- list(rows = rows, cut = cut, head = if (is.null(top)) arrow::Table$create(schema = reader$schema) else top$Slice(0, msg$show))
        }), none = function(e) NULL)
        if (is.null(path)) return(list())
        if (named) bind(list(name = msg$as, path = path))
        top <- as.data.frame(said$head)
        cells <- lapply(top, text)
        list(path = path, rows = said$rows, cut = said$cut,
             columns = lapply(seq_along(top), function(i) list(names(top)[i], if (is.numeric(top[[i]])) "number" else "text")),
             head = lapply(seq_len(nrow(top)), function(r) unname(lapply(cells, function(x) x[[r]]))))
    }

    # ---------------------------------------------------------- the table view

    texts <- function(x) {  # (nulls empty)
        s <- if (is.list(x)) vapply(x, function(v) paste(format(unlist(v)), collapse = ", "), "") else if (is.double(x) && !is.object(x)) format_numbers(x) else as.character(x)
        s[is.na(s)] <- ""
        s
    }
    format_numbers <- function(x) {
        s <- as.character(x)
        whole <- which(is.finite(x) & abs(x) < 1e15 & x == trunc(x))
        s[whole] <- sprintf("%.0f", x[whole])
        s[is.na(x)] <- ""
        s
    }
    column <- function(g, c) if (g$index) { if (c == 0) row.names(g$df) else g$df[[c]] } else g$df[[c + 1]]
    viewed <- function(g, c) if (is.null(g$view)) column(g, c) else column(g, c)[g$view]
    width <- function(g) length(g$df) + g$index
    kind <- function(x) if (is.object(x)) "text" else if (is.integer(x)) "int" else if (is.double(x)) "float" else "text"
    shown <- function(g) if (is.null(g$view)) nrow(g$df) else length(g$view)

    value <- function(msg) {
        v <- if (!is.null(msg$path)) mapped(msg$path, TRUE) else eval(parse(text = msg$expr), globalenv())
        if (is.matrix(v)) v <- as.data.frame(v)
        if (inherits(v, "ArrowTabular")) v <- as.data.frame(v)
        if (!is.data.frame(v)) return(list())
        g <- list(df = v, view = NULL, index = .row_names_info(v) > 0)
        id <- format(msg$id, scientific = FALSE)
        grids[[id]] <<- g
        if (length(grids) > 8) grids <<- utils::tail(grids, 8)
        list(grid = msg$id, rows = nrow(v), columns = lapply(seq_len(width(g)) - 1, function(c)
            list(if (g$index && c == 0) "index" else names(v)[c + 1 - g$index], kind(column(g, c)))))
    }

    passes <- function(g, f) {  # (a filter's tree, kerneltable.cpp's: the rows it takes)
        if (!is.null(f$of)) {
            m <- lapply(f$of, function(x) passes(g, x))
            return(if (f$op == "not") !m[[1]] else if (f$op == "and") m[[1]] & m[[2]] else m[[1]] | m[[2]])
        }
        low <- tolower(if (is.null(f$value)) "" else f$value)
        if (f$op == "text") {
            m <- rep(FALSE, nrow(g$df))
            for (c in seq_len(width(g)) - 1) m <- m | grepl(low, tolower(texts(column(g, c))), fixed = TRUE)
            return(m)
        }
        x <- column(g, f$col)
        number <- kind(x) != "text"
        t <- if (number && (f$op %in% c("null", "notnull") || isTRUE(f$numeric))) NULL else trimws(texts(x))
        null <- if (number) is.na(x) else is.na(x) | t %in% NULLS
        if (f$op == "null") return(null)
        if (f$op == "notnull") return(!null)
        if (f$op == "match") return(grepl(f$value, t, perl = TRUE) & !null)
        if (f$op == "has") return(grepl(low, tolower(if (is.null(t)) texts(x) else t), fixed = TRUE) & !null)
        if (f$op == "in") return(sub("^([^+-]+)[+-].*$", "\\1", tolower(if (is.null(t)) texts(x) else t)) %in% unlist(f$values))
        how <- get(c(gt = ">", ge = ">=", lt = "<", le = "<=", eq = "==", ne = "!=")[[f$op]])
        low <- trimws(low)
        if (isTRUE(f$numeric)) {
            n <- if (number) as.double(x) else suppressWarnings(as.double(t))
            m <- how(n, f$num)
            if (f$op %in% c("eq", "ne") && !number) m[is.na(n)] <- how(tolower(t[is.na(n)]), low)
            m[is.na(m)] <- FALSE
        } else m <- how(tolower(t), low)
        if (!isTRUE(f$literal)) m[null] <- f$op == "ne"
        m
    }

    order_rows <- function(g, msg) {
        keep <- NULL
        for (f in msg$filters) {
            m <- passes(g, f)
            keep <- if (is.null(keep)) m else keep & m
        }
        pos <- if (is.null(keep)) NULL else which(keep)
        for (k in rev(msg$sort)) {  # (each stable: the first one last)
            x <- column(g, k[[1]])
            if (!is.null(pos)) x <- x[pos]
            if (is.list(x) || is.factor(x)) x <- texts(x)
            by <- order(x, decreasing = !isTRUE(k[[2]]), na.last = TRUE, method = "radix")
            pos <- if (is.null(pos)) by else pos[by]
        }
        pos
    }

    groups <- function(g, msg) {  # (the rows shown by what some columns hold: their values, how many, sums; NULL: too many)
        by <- lapply(msg$by, function(c) trimws(texts(viewed(g, c))))
        key <- do.call(paste, c(lapply(by, function(v) paste0(nchar(v), ":", v)), sep = ""))
        first <- which(!duplicated(key))
        if (length(first) > msg$most) return(NULL)
        at <- match(key, key[first])
        sums <- lapply(msg$sum, function(c) {
            x <- as.double(viewed(g, c))
            some <- !is.na(x)
            total <- vapply(split(x[some], factor(at[some], levels = seq_along(first))), sum, 0)
            s <- sprintf("%.15g", total)
            s[tabulate(at[some], length(first)) == 0] <- ""
            s
        })
        rows <- tabulate(at, length(first))
        lapply(seq_along(first), function(i) list(lapply(by, function(v) v[[first[i]]]), rows[i], lapply(sums, function(s) s[[i]])))
    }

    find <- function(g, msg) {
        same <- if (tolower(msg$needle) == msg$needle) tolower else identity
        hit <- rep(FALSE, shown(g))
        for (c in if (msg$col >= 0) msg$col else seq_len(width(g)) - 1) hit <- hit | grepl(msg$needle, same(texts(viewed(g, c))), fixed = TRUE)
        at <- which(hit) - 1
        if (!length(at)) return(-1)
        near <- if (isTRUE(msg$forward)) at[at > msg$from] else at[at < msg$from]
        if (!length(near)) near <- at
        if (isTRUE(msg$forward)) near[1] else near[length(near)]
    }

    stats <- function(g, c) {  # (a part at a time, so that a column of a gigabyte is not written out once more)
        x <- viewed(g, c)
        numeric <- kind(x) != "text"
        part <- 2^20
        starts <- if (length(x)) seq(1, length(x), by = part) else numeric(0)
        of <- function(i) x[i:min(length(x), i + part - 1)]
        numbers <- function(p) { p <- as.double(p); p[is.finite(p)] }
        out <- list(col = c, count = length(x), nulls = 0, numeric = numeric)
        seen <- NULL
        n <- mean <- apart <- 0
        lo <- Inf
        hi <- -Inf
        short <- long <- NULL
        for (i in starts) {
            p <- of(i)
            if (numeric) {
                kept <- p[!is.na(p)]
                d <- numbers(p)
                if (length(d)) {
                    m <- mean(d)
                    apart <- apart + sum((d - m)^2) + (m - mean)^2 * n * length(d) / (n + length(d))
                    mean <- mean + (m - mean) * length(d) / (n + length(d))
                    n <- n + length(d)
                    lo <- min(lo, d)
                    hi <- max(hi, d)
                }
            } else {
                t <- trimws(texts(p))
                kept <- t[!(is.na(p) | t %in% NULLS)]
                if (length(kept)) {
                    lens <- nchar(kept)
                    short <- c(short, kept[which.min(lens)])
                    long <- c(long, kept[which.max(lens)])
                }
            }
            out$nulls <- out$nulls + length(p) - length(kept)
            if (length(seen) <= 100000) seen <- unique(c(seen, unique(kept)))
        }
        out$distinct <- min(length(seen), 100000)
        out$distinct_more <- length(seen) > 100000
        if (n > 0) {
            bins <- c(n, rep(0, 15))
            if (hi > lo) {
                bins <- rep(0, 16)
                for (i in starts) bins <- bins + tabulate(pmin(15, floor((numbers(of(i)) - lo) / (hi - lo) * 16)) + 1, 16)
            }
            out <- c(out, list(min = lo, max = hi, mean = mean, sd = if (n > 1) sqrt(apart / (n - 1)) else 0, bins = as.list(bins)))
        } else if (length(short)) out <- c(out, list(shortest = short[which.min(nchar(short))], longest = long[which.max(nchar(long))]))
        out
    }

    table <- function(msg) {
        id <- format(msg$of, scientific = FALSE)
        if (msg$op == "table_close") {
            grids[[id]] <<- NULL
            return(list())
        }
        g <- grids[[id]]
        if (is.null(g)) stop("the frame is no longer kept (the kernel restarted?)")
        # (As kerneldatapy.cpp's: the rows of the order blit names, not of one it gave up waiting for.)
        order_of <- function(n) if (is.null(n)) "0" else format(n, scientific = FALSE)
        if (msg$op != "table_order" && !is.null(at <- g$views[[order_of(msg$order)]])) g["view"] <- at
        if (msg$op == "table_rows") {
            n <- min(msg$count, max(0, shown(g) - msg$start))
            pos <- seq_len(n) + msg$start
            if (!is.null(g$view)) pos <- g$view[pos]
            cells <- lapply(seq_len(width(g)) - 1, function(c) texts(column(g, c)[pos]))
            return(list(rows = lapply(seq_len(n), function(r) lapply(cells, function(x) x[[r]])), numbers = as.list(pos - 1)))
        }
        if (msg$op == "table_order") {
            pos <- order_rows(g, msg)
            views <- list()
            was <- g$views[[order_of(msg$was)]]
            views[[order_of(msg$was)]] <- if (is.null(was)) list(NULL) else was
            views[[order_of(msg$order)]] <- list(pos)
            grids[[id]]["view"] <<- list(pos)
            grids[[id]]["views"] <<- list(views)
            at <- if (msg$keep < 0) NA else if (is.null(pos)) msg$keep + 1 else match(msg$keep + 1, pos)
            return(list(kept = if (is.na(at)) -1 else at - 1, rows = if (is.null(pos)) nrow(g$df) else length(pos)))
        }
        if (msg$op == "table_find") return(list(found = find(g, msg)))
        if (msg$op == "table_group") {
            found <- groups(g, msg)
            return(if (is.null(found)) list(many = TRUE) else list(groups = found))
        }
        list(stats = stats(g, msg$col))
    }

    # (An error's own words: not the colours and notes duckdb adds for a terminal.)
    said_of <- function(e) sub("\n+$", "", gsub("(^|\n)[^\n]{1,4} (Context|Error type): [^\n]*", "", gsub("\033\\[[0-9;]*m", "", conditionMessage(e))))

    # (Called from the helper: the answer printed, for it to catch.)
    call <- function(op, line) {
        msg <- jsonlite::fromJSON(line, simplifyVector = FALSE)
        out <- tryCatch({
            r <- if (startsWith(op, "table_")) table(msg) else switch(op, frames = frames(msg), share = share(msg), bind = bind(msg), sql = sql(msg), value = value(msg))
            c(r, list(ok = TRUE))
        }, error = function(e) list(ok = FALSE, kind = "Error", error = said_of(e)), interrupt = function(e) list(ok = FALSE, kind = "interrupted", error = "interrupted"))
        cat(jsonlite::toJSON(out, auto_unbox = TRUE, digits = NA, na = "null", null = "null"))
        utils::flush.console()
    }
}, envir = b)
# (On the search path, not among the notebook's own names.)
if ("blit:data" %in% search()) detach("blit:data", character.only = TRUE)
attach(list(.blit_data = b$call), name = "blit:data", warn.conflicts = FALSE)
})
)R";
// clang-format on
}  // namespace

std::string_view kernel_data_r() { return std::string_view(kR).substr(1); }

}  // namespace blit
