DROP TABLE IF EXISTS `filedata`;
DROP TABLE IF EXISTS `filename`;
DROP TABLE IF EXISTS `username`;
CREATE TABLE `username` (`token_id` BIGINT NOT NULL AUTO_INCREMENT, `user_id` VARCHAR(256) NOT NULL, `computer_id` VARCHAR(256) NOT NULL, `last_updated` TIMESTAMP NOT NULL, `token` VARCHAR(64) NOT NULL, PRIMARY KEY(`token_id`)) ENGINE=InnoDB;
CREATE TABLE `filename` (`filename_id` BIGINT NOT NULL AUTO_INCREMENT, `filepath` VARCHAR(256) NOT NULL, `filesize` BIGINT NOT NULL, `owner_id` BIGINT NOT NULL, `sha256` VARCHAR(64) NOT NULL, PRIMARY KEY(`filename_id`), FOREIGN KEY token_fk(owner_id) REFERENCES username(token_id)) ENGINE=InnoDB;
CREATE TABLE `filedata` (`filedata_id` BIGINT NOT NULL AUTO_INCREMENT, `filename_id` BIGINT NOT NULL, `content` BLOB NOT NULL, PRIMARY KEY(`filedata_id`), FOREIGN KEY filedata_fk(filename_id) REFERENCES filename(filename_id)) ENGINE=InnoDB;
CREATE UNIQUE INDEX index_username ON `username`(`user_id`);
CREATE UNIQUE INDEX index_token ON `username`(`token`);
CREATE UNIQUE INDEX index_filepath ON `filename`(`filepath`);
