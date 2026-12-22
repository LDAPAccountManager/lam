<?php

namespace LAM\TOOLS\IMPORT_EXPORT;

use htmlStatusMessage;
use LAMException;
use LamTemporaryFilesManager;

/*

 This code is part of LDAP Account Manager (http://www.ldap-account-manager.org/)
 Copyright (C) 2018 - 2026  Roland Gruber

 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

*/

/**
 * LDIF export.
 *
 * @author Roland Gruber
 * @package tools
 */

/** LDAP handle */
include_once __DIR__ . '/ldap.inc';

/**
 * Creates LDAP accounts for file upload.
 *
 * @author Roland Gruber
 * @package tools
 */
class Exporter {

	private const string DATA = 'data';
	private const string STATUS = 'status';
	private const string FILE = 'file';
	private const string OUTPUT = 'output';

	private string $baseDn;
	private string $searchScope;
	private string $filter;
	private string $attributes;
	private bool $includeSystem;
	private bool $saveAsFile;
	private string $format;
	private string $ending;

	/**
	 * Constructor.
	 *
	 * @param string $baseDn base DN
	 * @param string $searchScope search scope (base, one, sub)
	 * @param string $filter search filter
	 * @param string $attributes attributes to return
	 * @param bool $includeSystem include system attributes
	 * @param bool $saveAsFile return as file
	 * @param string $format output format (LDIF, CSV)
	 * @param string $ending line endings (windows, unix)
	 */
	public function __construct(string $baseDn, string $searchScope, string $filter, string $attributes, bool $includeSystem, bool $saveAsFile, string $format, string $ending) {
		$this->baseDn = $baseDn;
		$this->searchScope = $searchScope;
		$this->filter = $filter;
		$this->attributes = $attributes;
		$this->includeSystem = $includeSystem;
		$this->saveAsFile = $saveAsFile;
		$this->format = $format;
		$this->ending = $ending;
	}

	/**
	 * Starts the export process.
	 *
	 * @return string JSON result
	 */
	public function doExport(): string {
		try {
			$this->checkParameters();
			$results = $this->getLDAPData();
			return $this->writeDataAndReturnJson($results);
		}
		catch (LAMException $e) {
			$data = self::formatMessage('ERROR', $e->getTitle(), $e->getMessage());
			$status = [
				self::STATUS => 'failed',
				self::DATA => $data
			];
			return json_encode($status);
		}
	}

	/**
	 * Returns the HTML for an error message.
	 *
	 * @param string $type message type (e.g. INFO)
	 * @param string|null $title title
	 * @param string|null $message message
	 * @return string HTML
	 */
	public static function formatMessage(string $type, ?string $title, ?string $message): string {
		$msg = new htmlStatusMessage($type, $title, $message);
		ob_start();
		$msg->generateHTML(null, [$msg], [], true);
		$data = ob_get_contents();
		ob_clean();
		return $data;
	}

	/**
	 * Checks the input parameters for validity.
	 *
	 * @throws LAMException in case of errors
	 */
	private function checkParameters(): void {
		if (!get_preg($this->baseDn, 'dn')) {
			throw new LAMException(_('Please enter a valid DN in the field:'), _('Base DN'));
		}
	}

	/**
	 * Returns the LDAP entries
	 *
	 * @return array<string, string[]|string>[] LDAP entries
	 * @throws LAMException error reading data
	 */
	private function getLDAPData(): array {
		$attributes = preg_split('/,[ ]*/', $this->attributes);
		if ($this->includeSystem) {
			$attributes = array_merge($attributes, ['+', 'passwordRetryCount', 'accountUnlockTime', 'nsAccountLock',
				'nsRoleDN', 'passwordExpirationTime', 'pwdChangedTime']);
		}
		$attributes = array_unique($attributes);
		switch ($this->searchScope) {
			case 'base':
				return [ldapGetDN($this->baseDn, $attributes)];
			case 'one':
				$entries = ldapListDN($this->baseDn, $this->filter, $attributes);
				usort($entries, compareLDAPEntriesByDn(...));
				return $entries;
			case 'sub':
				$entries = searchLDAP($this->baseDn, $this->filter, $attributes);
				usort($entries, compareLDAPEntriesByDn(...));
				return $entries;
			default:
				throw new LAMException('Invalid scope');
		}
	}

	/**
	 * Writes the entries to file/response and prints JSON.
	 *
	 * @param array<string, string[]|string>[] $entries LDAP entries
	 * @return string JSON
	 * @throws LAMException error writing PDF
	 */
	private function writeDataAndReturnJson(array &$entries): string {
		$lineEnding = ($this->ending === 'windows') ? "\r\n" : "\n";
		if ($this->format === 'csv') {
			$output = $this->getCsvOutput($entries, $lineEnding);
		}
		elseif ($this->format === 'ldif') {
			$output = $this->getLdifOutput($entries, $lineEnding);
		}
		else {
			throw new LAMException(_('Invalid format'));
		}
		if ($this->saveAsFile) {
			$temporaryFilesManager = new LamTemporaryFilesManager();
			$filename = $temporaryFilesManager->registerTemporaryFile('.' . $this->format);
			$handle = $temporaryFilesManager->openTemporaryFileForWrite($filename);
			fwrite($handle, $output);
			fclose($handle);
			return json_encode([
				self::FILE => $temporaryFilesManager->getDownloadLink($filename),
				self::STATUS => 'done'
			]);
		}
		return json_encode([
			self::OUTPUT => htmlspecialchars($output, ENT_NOQUOTES),
			self::STATUS => 'done'
		]);
	}

	/**
	 * Converts the given LDAP entries to CSV format.
	 *
	 * @param array<string, string[]|string>[] $entries entries
	 * @param string $lineEnding line ending
	 * @return string CSV
	 */
	private function getCsvOutput(array &$entries, string $lineEnding): string {
		$attributeNames = [];
		foreach ($entries as $entry) {
			$entryAttributeNames = array_keys($entry);
			foreach ($entryAttributeNames as $name) {
				if (!in_array($name, $attributeNames)) {
					$attributeNames[] = $name;
				}
			}
		}
		$attributeNames = array_delete(['dn'], $attributeNames);
		sort($attributeNames);
		array_unshift($attributeNames, 'dn');

		$attributeNamesQuoted = array_map($this->escapeCsvAndAddQuotes(...), $attributeNames);
		$output = '';
		// header
		$output .= implode(',', $attributeNamesQuoted) . $lineEnding;
		// content
		foreach ($entries as $entry) {
			$values = [];
			foreach ($attributeNames as $name) {
				if (!isset($entry[$name])) {
					$values[] = $this->escapeCsvAndAddQuotes('');
				}
				elseif (is_array($entry[$name])) {
					$values[] = $this->escapeCsvAndAddQuotes(implode(' | ', $entry[$name]));
				}
				else {
					$values[] = $this->escapeCsvAndAddQuotes($entry[$name]);
				}
			}
			$output .= implode(',', $values) . $lineEnding;
		}
		return $output;
	}

	/**
	 * Escapes a CSV value and adds quotes around it.
	 *
	 * @param string $value CSV value
	 * @return string escaped and quoted value
	 */
	private function escapeCsvAndAddQuotes(string $value): string {
		return '"' . str_replace('"', '""', $value) . '"';
	}

	/**
	 * Converts the given LDAP entries to LDIF format.
	 *
	 * @param array<string, string[]|string>[] $entries entries
	 * @param string $lineEnding line ending
	 * @return string LDIF
	 */
	private function getLdifOutput(array &$entries, string $lineEnding): string {
		$output = '#' . $lineEnding;
		$output .= '# ' . _('Base DN') . ': ' . $this->baseDn . $lineEnding;
		$output .= '# ' . _('Search scope') . ': ' . $this->searchScope . $lineEnding;
		$output .= '# ' . _('Search filter') . ': ' . $this->filter . $lineEnding;
		$output .= '# ' . _('Total entries') . ': ' . count($entries) . $lineEnding;
		$output .= '#' . $lineEnding;
		$output .= '# Generated by LDAP Account Manager on ' . date('Y-m-d H:i:s') . $lineEnding;
		$output .= $lineEnding;
		$output .= $lineEnding;
		$output .= 'version: 1';
		$output .= $lineEnding;
		$output .= $lineEnding;
		foreach ($entries as $entry) {
			$output .= 'dn: ' . $entry['dn'] . $lineEnding;
			unset($entry['dn']);
			ksort($entry);
			foreach ($entry as $attributeName => $values) {
				foreach ($values as $value) {
					if ($this->isPlainAscii($value)) {
						$output .= $this->wrapLdif($attributeName . ': ' . $value, $lineEnding) . $lineEnding;
					}
					else {
						$output .= $this->wrapLdif($attributeName . ':: ' . base64_encode($value), $lineEnding) . $lineEnding;
					}
				}
			}
			$output .= $lineEnding;
		}

		return $output;
	}

	/**
	 * Splits the LDIF line if needed.
	 *
	 * @param string $content line content
	 * @param string $lineEnding line ending
	 * @return string wrapped string
	 */
	private function wrapLdif(string $content, string $lineEnding): string {
		$line_length = 76;
		if (strlen($content) <= $line_length) {
			return $content;
		}
		$wrappedContent = substr($content, 0, $line_length) . $lineEnding;
		$contentLeft = substr($content, $line_length);
		$line_length -= 1;
		$lines = str_split($contentLeft, $line_length);
		foreach ($lines as $line) {
			$wrappedContent .= ' ' . $line . $lineEnding;
		}
		return trim($wrappedContent);
	}

	/**
	 * Checks if the value is plain ASCII.
	 *
	 * @param string $content content to check
	 * @return bool is plain ASCII
	 */
	private function isPlainAscii($content) {
		for ($i = 0; $i < strlen($content); $i++) {
			if (ord($content[$i]) < 32 || ord($content[$i]) > 127) {
				return false;
			}
		}
		return true;
	}

}
